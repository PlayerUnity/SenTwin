#include "player/PlayerSceneSession.h"
#include "core/ResourceWorkAdmission.h"
#include "core/ResourceCommitBudget.h"
#include "core/Log.h"
#include "assets/AssetUuid.h"
#include "scene/Scene.h"
#include "scene/SceneAuthoringSnapshot.h"
#include "input/InputDeviceState.h"
#include "runtime/ValidationBehaviors.h"
#include "BuildVersion.h"
#include <nlohmann/json.hpp>
#include <condition_variable>
#include <fstream>
#include <iostream>
#include <mutex>
#include <thread>
using namespace sentwin;
using namespace sentwin::player;
namespace fs = std::filesystem;
using Json = nlohmann::json;
namespace {
void require(bool value, const std::string& message) { if (!value) throw std::runtime_error(message); }
void write(const fs::path& path, const std::string& bytes) {
    fs::create_directories(path.parent_path()); std::ofstream out(path, std::ios::binary); out << bytes;
    require(bool(out), "Fixture write");
}
struct Gate {
    std::mutex mutex; std::condition_variable changed;
    ScenePrepareCheckpoint checkpoint = ScenePrepareCheckpoint::BeforeRead;
    bool entered = false, released = false, used = false, timed_out = false;
    unsigned finished = 0;
    std::thread::id worker;
    void observe(ScenePrepareCheckpoint stage, std::stop_token) {
        std::unique_lock lock(mutex);
        if (stage == ScenePrepareCheckpoint::Finished) { ++finished; changed.notify_all(); return; }
        if (stage != checkpoint || used) return;
        used = true; entered = true; worker = std::this_thread::get_id(); changed.notify_all();
        // Intentionally ignores cancellation to simulate a late CPU reader.
        timed_out = !changed.wait_for(lock, std::chrono::seconds(10), [&] { return released; });
        require(!timed_out, "Controlled gate timeout");
    }
    void wait_entered() {
        std::unique_lock lock(mutex);
        require(changed.wait_for(lock, std::chrono::seconds(10), [&] { return entered; }), "Worker did not reach barrier");
    }
    void wait_finished(unsigned count = 1) {
        std::unique_lock lock(mutex);
        require(changed.wait_for(lock, std::chrono::seconds(10), [&] { return finished >= count; }), "Worker did not finish");
        require(!timed_out, "Owner waited for a gated worker instead of detaching it");
    }
    void release() { std::lock_guard lock(mutex); released = true; changed.notify_all(); }
    ~Gate() { release(); }
};
struct Fixture {
    fs::path root = fs::temp_directory_path() / ("SenTwinScenePreparation-" + generate_asset_uuid());
    PlayerRuntimeContext context;
    Json a, b;
    Fixture() {
        context.scene_mode = true; context.content_root = root / "Package"; context.data_root = context.content_root / "Data";
        context.project_uuid = "scene-preparation-test"; context.startup_scene_uuid = "scene-a"; context.product_name = "SenTwin Test";
        a = {{"version",6},{"game_objects",Json::array({{{"id","a"},{"name","A"},{"parent_id",""},
            {"components",Json::array({{{"type","Transform"},{"position",{0,0,0}},{"rotation",{0,0,0}},{"scale",{1,1,1}}},{{"type","Camera"}}})}}})}};
        b = a; b["game_objects"][0]["id"] = "b"; b["game_objects"][0]["name"] = "B";
        b["game_objects"][0]["components"].push_back({{"type","Behavior"},{"behavior_type_id",runtime::kSpawnerBehaviorTypeId}});
        b["game_objects"][0]["components"].push_back({{"type","UIRect"}});
        b["game_objects"][0]["components"].push_back({{"type","UIImage"},{"texture_uuid","b-texture"}});
        write(context.data_root / "A.scene", a.dump()); write(context.data_root / "B.scene", b.dump());
        write(context.data_root / "C.scene", a.dump());
        // Payload deliberately is not decoded during preparation: normal texture streaming owns it.
        write(context.data_root / "Artifacts/B.texture", "deferred texture payload");
        PlayerManifest manifest; manifest.engine_version = build::EngineVersion;
        manifest.project_uuid = context.project_uuid; manifest.product_name = context.product_name; manifest.startup_scene_uuid = "scene-a";
        manifest.scenes = {{"scene-a","A.scene",true},{"scene-b","B.scene",true},{"scene-c","C.scene",true}};
        manifest.resources = {{"scene-a",assets::AssetType::Scene,PlayerResourceStorage::Asset,"A.scene",6,{}},
            {"scene-b",assets::AssetType::Scene,PlayerResourceStorage::Asset,"B.scene",6,{"b-texture"}},
            {"scene-c",assets::AssetType::Scene,PlayerResourceStorage::Asset,"C.scene",6,{}},
            {"b-texture",assets::AssetType::Texture,PlayerResourceStorage::Artifact,"Artifacts/B.texture",2,{}}};
        for (const auto& resource : manifest.resources) {
            std::string hash; const auto path = context.data_root / resource.relative_path;
            require(player_file_sha256(path, hash).success(), "Fixture hash");
            manifest.files.push_back({resource.relative_path,fs::file_size(path),hash});
        }
        require(validate_player_manifest(manifest).success(), "Fixture manifest"); context.packaged_manifest = std::move(manifest);
    }
    ~Fixture() { std::error_code ignored; fs::remove_all(root, ignored); }
    void start(PlayerSceneSession& session) {
        auto loaded = session.load(context, root / "User"); require(loaded.success(), loaded.message);
        auto started = session.start(); require(started.success(), started.message);
    }
};
void pump(PlayerSceneSession& session, core::ResourceCommitBudget& ledger, uint64_t frame) {
    core::CommitFrameBinding binding(ledger, frame); session.pump_scene_preparation();
}
void running_preparation() {
    Fixture fixture; auto gate = std::make_shared<Gate>(); auto admission = std::make_shared<core::ResourceWorkAdmission>();
    PlayerSceneSession session(admission, [gate](auto stage, auto stop) { gate->observe(stage, stop); }); fixture.start(session);
    const auto a_id = session.render_scene().game_object_for_camera()->id();
    require(session.request_scene_switch("scene-a").code == SceneSwitchCode::NoChange, "Current Scene NoChange");
    const auto request = session.request_scene_switch("scene-b"); require(request.request_id.value != 0, "Stable RequestId");
    gate->wait_entered(); require(gate->worker != std::this_thread::get_id(), "Preparation ran on owner thread");
    require(session.scene_switch_status().phase == SceneSwitchPhase::Reading, "Reading stage was not observable");
    input::InputDeviceState input;
    for (unsigned frame = 0; frame < 20; ++frame) {
        session.tick(input, 1.f/60, 800, 600);
        const auto again = session.request_scene_switch("scene-b");
        require(again.code == SceneSwitchCode::Reused && again.request_id == request.request_id, "Duplicate target created another request");
    }
    require(session.completed_physics_steps() == 20 && session.object_count() == 1 && session.running(), "A stopped while B prepared");
    require(admission->statistics().outstanding == 1 && admission->statistics().running == 1, "Rapid repeated requests multiplied work/retained descriptors");
    require(session.request_scene_switch("scene-c").code == SceneSwitchCode::Busy, "Busy target queued");
    require(session.request_scene_switch("scene-a").code == SceneSwitchCode::NoChange, "Current Scene while busy");
    gate->release(); gate->wait_finished();
    session.pump_scene_preparation();
    require(!session.scene_switch_status().required_data_ready, "Handoff bypassed main-thread commit budget");
    core::ResourceCommitBudget ledger;
    { core::CommitFrameBinding binding(ledger,1); ledger.finish(core::CommitLane::Model,core::CommitReason::ModelPublish,0,19);
      session.pump_scene_preparation(); require(!session.scene_switch_status().required_data_ready, "Exhausted frame budget ignored"); }
    pump(session,ledger,2);
    const auto ready = session.scene_switch_status();
    require(ready.phase == SceneSwitchPhase::AwaitingCommit && ready.required_data_ready && !ready.committed() &&
        ready.streaming_resources_pending && ready.candidate_object_count == 1, "Preparation falsely reported committed/all resources loaded");
    require(session.object_count() == 1 && session.render_scene().game_object_for_camera()->id() == a_id &&
        !session.render_scene().game_object(GameObjectId("b")), "Candidate published objects/behavior/camera before commit");
    session.tick(input,1.f/60,800,600); require(session.completed_physics_steps() == 21, "A stopped after readiness");
    require(admission->statistics().reserved_working_bytes > 0, "Retained candidate has no budget lease");
    require(session.cancel_scene_switch(request.request_id), "Ready candidate cancel");
    require(session.scene_switch_status().phase == SceneSwitchPhase::Cancelled && admission->statistics().outstanding == 0 &&
        admission->statistics().reserved_working_bytes == 0, "Cancellation retained candidate/budget");
}
void failed_preparation(bool missing) {
    Fixture fixture; auto gate = std::make_shared<Gate>(); auto admission = std::make_shared<core::ResourceWorkAdmission>();
    PlayerSceneSession session(admission,[gate](auto stage,auto stop){gate->observe(stage,stop);}); fixture.start(session);
    const auto request = session.request_scene_switch("scene-b"); gate->wait_entered();
    if (missing) fs::remove(fixture.context.data_root / "Artifacts/B.texture");
    else write(fixture.context.data_root / "B.scene", "{broken");
    gate->release(); gate->wait_finished(); core::ResourceCommitBudget ledger; pump(session,ledger,1);
    const auto status = session.scene_switch_status();
    require(status.phase == SceneSwitchPhase::Failed && status.code == (missing ? SceneSwitchCode::MissingResource : SceneSwitchCode::InvalidScene) &&
        !status.message.empty() && !status.committed() && status.request_id == request.request_id, "Structured preparation failure");
    require(session.running() && session.object_count() == 1 && admission->statistics().outstanding == 0, "Failure disturbed A or leaked budget");
    require(session.request_scene_switch("B.scene").code == SceneSwitchCode::InvalidTarget, "Path used as runtime entry");
}
void candidate_bytes_must_match_manifest() {
    Fixture fixture;
    auto gate = std::make_shared<Gate>(); gate->checkpoint = ScenePrepareCheckpoint::AfterRead;
    auto admission = std::make_shared<core::ResourceWorkAdmission>();
    PlayerSceneSession session(admission,[gate](auto stage,auto stop){gate->observe(stage,stop);});
    fixture.start(session);
    const auto file = fixture.context.data_root / "B.scene";
    auto altered = fixture.b;
    altered["game_objects"][0]["name"] = "X"; // Same length and valid Scene, different content.
    require(altered.dump().size() == fixture.b.dump().size(), "Fixture must keep the published file size");
    write(file,altered.dump());
    const auto request = session.request_scene_switch("scene-b");
    gate->wait_entered(); // The worker now owns unpublished bytes of X.
    session.tick(input::InputDeviceState{},1.f/60,800,600);
    write(file,fixture.b.dump()); // A second open can now see the correct hash.
    gate->release();gate->wait_finished();
    core::ResourceCommitBudget ledger; pump(session,ledger,1);
    const auto status = session.scene_switch_status();
    require(status.request_id == request.request_id && status.phase == SceneSwitchPhase::Failed &&
        status.code == SceneSwitchCode::InvalidScene && !status.required_data_ready &&
        status.message.find("integrity mismatch") != std::string::npos,
        "Candidate bytes must not be authorized by hashing a second open of the Scene");
    require(session.running() && session.active_scene_uuid() == "scene-a" && session.completed_physics_steps() == 1 &&
        !session.render_scene().game_object(GameObjectId("b")) && admission->statistics().outstanding == 0 &&
        admission->statistics().reserved_working_bytes == 0, "Scene integrity failure disturbed A or retained a lease");
    const auto retry=session.request_scene_switch("scene-b");gate->wait_finished(2);pump(session,ledger,2);
    require(session.scene_switch_status().required_data_ready && retry.request_id != request.request_id,
        "Original published Scene could not be prepared again");
    require(session.cancel_scene_switch(retry.request_id), "Clean retry did not cancel");
}
void cancelled_and_late() {
    Fixture fixture; auto gate = std::make_shared<Gate>(); gate->checkpoint = ScenePrepareCheckpoint::BeforePublish;
    auto admission = std::make_shared<core::ResourceWorkAdmission>();
    PlayerSceneSession session(admission,[gate](auto stage,auto stop){gate->observe(stage,stop);}); fixture.start(session);
    const auto old = session.request_scene_switch("scene-b"); gate->wait_entered();
    require(session.cancel_scene_switch(old.request_id) && session.scene_switch_status().phase == SceneSwitchPhase::Cancelled, "Running cancellation");
    require(session.request_scene_switch("scene-c").code == SceneSwitchCode::Busy, "Cancelled worker allowed unbounded replacement jobs");
    require(admission->statistics().reserved_working_bytes > 0, "Cancelled in-flight CPU data lost its real memory lease");
    session.shutdown(); fixture.start(session);
    const auto current = session.request_scene_switch("scene-c"); require(current.request_id != old.request_id, "RequestId reused across lifecycle");
    gate->wait_finished(); core::ResourceCommitBudget ledger; pump(session,ledger,1);
    require(session.scene_switch_status().request_id == current.request_id && session.scene_switch_status().required_data_ready, "New lifecycle preparation");
    gate->release(); gate->wait_finished(2); pump(session,ledger,2);
    require(session.scene_switch_status().request_id == current.request_id && session.running() && session.object_count() == 1 &&
        !session.cancel_scene_switch(old.request_id), "Late result entered new Player generation");
    session.cancel_scene_switch(current.request_id); require(admission->statistics().outstanding == 0, "Late result budget leaked");
}
void queued_and_shutdown() {
    Fixture fixture; auto limits = core::ResourceWorkLimits{}; limits.total = limits.cpu = limits.io = limits.concurrent[0] = 1;
    auto admission = std::make_shared<core::ResourceWorkAdmission>(limits);
    auto blocker = admission->request({}); auto permit = blocker->try_start(); require(bool(permit), "Admission blocker");
    auto gate = std::make_shared<Gate>();
    { PlayerSceneSession session(admission,[gate](auto stage,auto stop){gate->observe(stage,stop);}); fixture.start(session);
      const auto request = session.request_scene_switch("scene-b");
      require(session.scene_switch_status().phase == SceneSwitchPhase::Queued, "Preparation bypassed shared admission");
      session.cancel_scene_switch(request.request_id); gate->wait_finished(); session.pump_scene_preparation();
      require(admission->statistics().outstanding == 1, "Queued cancellation leaked ticket"); }
    permit.finish(); blocker->release_retained();
    auto late = std::make_shared<Gate>(); late->checkpoint = ScenePrepareCheckpoint::AfterValidation;
    { PlayerSceneSession session(admission,[late](auto stage,auto stop){late->observe(stage,stop);}); fixture.start(session);
      session.request_scene_switch("scene-b"); late->wait_entered();
      session.shutdown(); require(!session.running() && session.object_count() == 0, "Shutdown did not detach request"); }
    late->release(); late->wait_finished();
    require(admission->statistics().outstanding == 0 && admission->statistics().reserved_working_bytes == 0, "Shutdown worker cleanup leaked budget");
}
}
#ifndef SENTWIN_SCENE_PREPARATION_FIXTURE_ONLY
int main() {
    const auto logs = fs::temp_directory_path() / ("SenTwinScenePreparationLogs-" + generate_asset_uuid());
    try {
        Log::init(logs,"SenTwinScenePreparationTests",false);
        running_preparation(); failed_preparation(false); failed_preparation(true); candidate_bytes_must_match_manifest();
        cancelled_and_late(); queued_and_shutdown();
        Log::shutdown(); fs::remove_all(logs);
        std::cout << "Scene preparation: shared admission/budget, A ticking, UUID requests, cancellation, late results and shutdown passed\n";
        return 0;
    } catch (const std::exception& error) { Log::shutdown(); std::cerr << error.what() << '\n'; return 1; }
}

#endif
