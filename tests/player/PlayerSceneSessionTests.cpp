#include "player/PlayerSceneSession.h"
#include "player/PlayerRuntimeContext.h"
#include "core/ProjectContext.h"
#include "core/Log.h"
#include "core/ResourceCommitBudget.h"
#include "core/Utf8Path.h"
#include "input/InputDeviceState.h"
#include "input/InputSystem.h"
#include "assets/input/InputActionAssetSerializer.h"
#include "scene/TransformComponent.h"
#include "scene/ColliderComponent.h"
#include "scene/RigidbodyComponent.h"
#include "scene/BehaviorComponent.h"
#include "runtime/ValidationBehaviors.h"
#include "runtime/DotNetHost.h"
#include "scene/ScriptComponent.h"
#include "scene/UICanvasComponent.h"
#include "scene/PointLightComponent.h"
#include "scene/SpotLightComponent.h"
#include "scene/UIRectComponent.h"
#include "scene/UIInputFieldComponent.h"
#include "runtime/SceneRuntimeMutation.h"
#include "runtime/ui/SceneUIInteractionCache.h"
#include "scene/Scene.h"
#include "BuildVersion.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <map>
#include <algorithm>
#include <stdexcept>
#include <thread>
#include <chrono>
#define NOMINMAX
#include <windows.h>
namespace fs = std::filesystem;
using namespace sentwin::player;
using Json = nlohmann::json;
namespace {
void require(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
void save(const fs::path& file, const Json& data) { std::ofstream(file, std::ios::binary) << data.dump(2); }
std::map<fs::path, std::string> files(const fs::path& root) {
    std::map<fs::path, std::string> result;
    for (const auto& entry : fs::recursive_directory_iterator(root)) if (entry.is_regular_file()) {
        std::ifstream stream(entry.path(), std::ios::binary);
        result.emplace(entry.path().lexically_relative(root), std::string(std::istreambuf_iterator<char>(stream), {}));
    }
    return result;
}
struct Fixture {
    fs::path root = fs::temp_directory_path() / ("SenTwinPlayerScene-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
    Fixture() { fs::create_directories(root); }
    ~Fixture() { std::error_code error; fs::remove_all(root, error); }
};
struct Backend final : sentwin::input::IPlatformInputBackend {
    sentwin::input::InputDeviceState state;
    bool locked = false, captured = false;
    unsigned polls = 0;
    void begin_frame() override { state.begin_frame(); }
    void poll_platform_input() override { ++polls; }
    void end_frame() override { state.end_frame(); }
    void reset() override { state.reset(); }
    sentwin::input::InputDeviceState snapshot() const override { return state; }
    bool set_cursor_capture(sentwin::input::CursorCaptureMode mode) override {
        locked = mode == sentwin::input::CursorCaptureMode::Locked; return true;
    }
    sentwin::input::CursorCaptureMode cursor_capture() const noexcept override {
        return locked ? sentwin::input::CursorCaptureMode::Locked : sentwin::input::CursorCaptureMode::Free;
    }
    bool set_cursor_locked(bool value) override { locked = value; return true; }
    bool set_editor_mouse_capture(bool value) override { captured = value; return true; }
    bool cursor_locked() const noexcept override { return locked; }
    bool editor_mouse_capture() const noexcept override { return captured; }
};

void runtime_field_cache_tests() {
    using namespace sentwin::runtime;
    using namespace sentwin::runtime::ui;
    Scene scene;
    auto& canvas=scene.create_game_object("Canvas");
    canvas.add_component<TransformComponent>();canvas.add_component<UICanvasComponent>();
    const auto canvas_id=canvas.id();
    auto& object=scene.create_game_object("InputField");
    object.add_component<TransformComponent>();object.add_component<UIRectComponent>();
    auto* field=object.add_component<UIInputFieldComponent>();const auto field_id=object.id();
    require(scene.set_game_object_parent(field_id,canvas_id),"Field cache hierarchy");
    scene.begin_play_runtime(1,1);
    const UIPointerScope scope{"project-a","field-cache",scene.lifetime_generation(),1,1,1};
    SceneUIInteractionCache cache;RuntimeUIInputFieldSystem text;
    const auto prepare=[&]{cache.prepare(scene,scope,{800,600});};prepare();
    const auto set=[&](RuntimeTextOperation operation,bool value) {
        RuntimeMutationRequest request;request.kind=RuntimeMutationRequest::Kind::EditInputField;
        request.target_id=field_id;request.component_identity=field->instance_identity();
        request.property_id=static_cast<std::uint32_t>(operation);request.value=value;
        request.play_session_generation=PlaySessionGeneration{1};request.runtime_epoch=RuntimeEpoch{1};
        require(apply_scene_runtime_mutation(scene,request,true,&text).success(),"Actual runtime field config mutation");
        prepare();
        require(cache.fields().size()==1&&cache.fields().front().data==field->data(),
            "Runtime field config must invalidate derived UI cache");
    };
    set(RuntimeTextOperation::ReadOnly,true);
    set(RuntimeTextOperation::Password,true);
    set(RuntimeTextOperation::Interactable,false);
    const auto hit_surface=[&](const auto& c){return c.game_object_id==field_id&&c.raycast_target;};
    require(std::ranges::none_of(cache.commands(),hit_surface),"Non-interactable field cannot keep cached hit surface");
    const auto generation=scene.content_generation(),rebuilds=cache.rebuild_count();
    set(RuntimeTextOperation::Interactable,false);
    require(scene.content_generation()==generation&&cache.rebuild_count()==rebuilds,
        "No-change runtime config must not rebuild the Scene UI cache");
    set(RuntimeTextOperation::Interactable,true);
    require(std::ranges::any_of(cache.commands(),hit_surface),"Re-enabled field restores its original hit surface");
    scene.begin_stop_runtime(2);text.reset();cache.invalidate();
}
}
int main(int argc, char** argv) {
    try {
        Fixture fixture;
        const auto package = fixture.root / sentwin::core::path_from_utf8("中文 包");
        const auto data = package / "Data";
        const auto user = fixture.root / "User";
        fs::create_directories(data / "Scenes"); fs::create_directories(data / "Artifacts");
        Log::init(user / "Logs", "PlayerSceneTests", false);
        struct Logs { ~Logs() { Log::shutdown(); } } logs;
        runtime_field_cache_tests();
        PlayerRuntimeContext context;
        context.scene_mode = true; context.content_root = package; context.data_root = data;
        context.product_name = "测试"; context.project_uuid = "project-a";
        context.startup_scene_uuid = "startup-scene";
        // Diagnostic Manifest path is intentionally wrong: UUID index is authoritative.
        context.scenes = {{"startup-scene", "old-name.nscene", true}};
        Json index{{"FormatVersion", 1}, {"ProjectUuid", "project-a"},
            {"Assets", Json::array({{{"AssetUuid", "startup-scene"}, {"RelativePath", "Scenes/main.nscene"}}})},
            {"Artifacts", Json::array()}};
        save(data / "AssetIndex.json", index);
        Json scene{{"version", 5}, {"game_objects", Json::array({{
            {"id", "test-cube"}, {"parent_id", ""}, {"name", "中文 Cube"}, {"active", true},
            {"components", Json::array({{{"type", "Transform"},
                {"position", {0, 0, 0}}, {"rotation", {0, 0, 0}}, {"scale", {1, 1, 1}}}})}
        }})}};
        scene["game_objects"][0]["components"].push_back({{"type", "PointLight"}, {"data_version", 1},
            {"color", {1,1,1}}, {"intensity", 2}, {"range", 10}});
        scene["game_objects"][0]["components"].push_back({{"type", "SpotLight"}, {"data_version", 1},
            {"color", {1,1,1}}, {"intensity", 1}, {"range", 10}, {"inner_spot_angle", 30}, {"outer_spot_angle", 30}});
        save(data / "Scenes/main.nscene", scene);
        // Legacy v1 single-Scene packages still start, and the same allowlist
        // blocks a disabled or unlisted Scene even when AssetIndex contains it.
        fs::path resolved_scene;
        require(resolve_player_scene_path(context, "startup-scene", resolved_scene).success() &&
            resolved_scene == data / "Scenes/main.nscene", "Legacy UUID resolver ignored AssetIndex");
        auto restricted = context;
        restricted.scenes[0].enabled = false;
        require(resolve_player_scene_path(restricted, "startup-scene", resolved_scene).status == PlayerStartupStatus::SceneUnavailable,
            "Disabled legacy Scene was resolved");
        PlayerSceneSession denied;
        require(denied.load(restricted, user).status == PlayerStartupStatus::StartupSceneMissing && denied.object_count() == 0,
            "Disabled legacy startup loaded from index");
        restricted.scenes.clear();
        require(resolve_player_scene_path(restricted, "startup-scene", resolved_scene).status == PlayerStartupStatus::SceneUnavailable &&
            denied.load(restricted, user).status == PlayerStartupStatus::StartupSceneMissing, "Unlisted legacy Scene loaded from index");
        restricted = context; restricted.scenes.push_back(restricted.scenes[0]);
        require(resolve_player_scene_path(restricted, "startup-scene", resolved_scene).status == PlayerStartupStatus::InvalidManifest,
            "Duplicate legacy Scene UUID accepted");
        for (const auto& rejected : {std::string("中文 Cube"), std::string("Scenes/main.nscene"), sentwin::core::path_to_utf8(resolved_scene)})
            require(resolve_player_scene_path(context, rejected, resolved_scene).status == PlayerStartupStatus::SceneUnavailable,
                "Legacy names/paths must not act as Scene UUID aliases");
        const auto initial = files(package);
        PlayerSceneSession session;
        auto result = session.load(context, user);
        if (!result.success()) throw std::runtime_error(result.message);
        require(session.object_count() == 1 && !session.running(), "Scene not loaded transactionally by UUID");
        require(session.render_scene().game_object(GameObjectId("test-cube"))->component<sentwin::scene::PointLightComponent>() &&
            session.render_scene().game_object(GameObjectId("test-cube"))->component<sentwin::scene::SpotLightComponent>(),
            "Packaged Player must preserve Point/Spot components without a lighting implementation");
        result = session.start();
        if (!result.success()) throw std::runtime_error("Runtime start failed: " + result.message);
        require(session.running(), "Runtime start failed");
        require(session.start().success(), "Duplicate start failed");
        sentwin::input::InputDeviceState input;
        session.tick(input, 1.0f / 60.0f, 1280, 720);
        require(session.completed_physics_steps() == 1, "Player did not execute one fixed step");
        require(!session.step_runtime(), "Step accepted while playing");
        require(session.pause_runtime(), "Pause rejected");
        session.tick(input, 1.0f, 1280, 720);
        require(session.completed_physics_steps() == 1, "Paused Player advanced Physics");
        require(session.step_runtime() && !session.step_runtime(), "Duplicate Step accepted");
        session.tick(input, 10.0f, 1280, 720);
        require(session.completed_physics_steps() == 2, "Step did not run exactly one fixed step");
        session.tick(input, 1.0f, 1280, 720);
        require(session.completed_physics_steps() == 2, "Step did not return to Pause");
        require(session.resume_runtime(), "Resume rejected");
        session.tick(input, 10.0f, 1280, 720);
        require(session.completed_physics_steps() == 10, "Maximum fixed-step budget not respected");
        session.shutdown(); session.shutdown();
        require(!session.running() && session.object_count() == 0, "Shutdown retained Scene/Runtime");
        session.tick(input, 1.0f, 1280, 720);
        require(session.completed_physics_steps() == 0, "Stopped Player continued physics");
        require(files(package) == initial, "Player wrote to published Data");
        require(!fs::exists(data / "Assets") && !fs::exists(data / "Library") && !fs::exists(data / "ProjectSettings"), "Player bootstrapped editor project directories");
        PlayerSceneSession failed_runtime;
        auto missing_input = context; missing_input.input_asset_uuid = "missing-input";
        require(failed_runtime.load(missing_input, user).success(), "Scene with missing runtime input did not load");
        require(!failed_runtime.start().success() && !failed_runtime.running() && failed_runtime.object_count() == 0,
            "Runtime initialization failure did not roll back Scene");
        failed_runtime.shutdown();
        auto missing_vm = context; missing_vm.dotnet_runtime_version = "10.0.0";
        require(failed_runtime.load(missing_vm, user).success(), "Scene session could not reopen after rollback");
        require(!failed_runtime.start().success() && failed_runtime.object_count() == 0, "Missing packaged VM did not roll back");
        require(files(package) == initial, "Failed runtime initialization modified Data");
        PlayerSceneSession missing;
        fs::remove(data / "Scenes/main.nscene");
        require(missing.load(context, user).status == PlayerStartupStatus::StartupSceneMissing, "Missing Scene classification failed");
        save(data / "Scenes/main.nscene", {{"version", 999}, {"game_objects", Json::array()}});
        require(missing.load(context, user).status == PlayerStartupStatus::InvalidScene, "Future Scene version accepted");
        std::ofstream(data / "Scenes/main.nscene") << "{corrupt";
        require(missing.load(context, user).status == PlayerStartupStatus::InvalidScene && missing.object_count() == 0, "Corrupt Scene partially committed");
        auto cyclic = scene; cyclic["game_objects"][0]["parent_id"] = "test-cube";
        save(data / "Scenes/main.nscene", cyclic);
        require(missing.load(context, user).status == PlayerStartupStatus::InvalidScene, "Cyclic Scene accepted");
        save(data / "Scenes/main.nscene", scene);
        auto duplicate = index; duplicate["Assets"].push_back(index["Assets"][0]);
        save(data / "AssetIndex.json", duplicate);
        require(missing.load(context, user).status == PlayerStartupStatus::InvalidAssetIndex, "Duplicate asset UUID accepted");
        index["ProjectUuid"] = "project-b"; save(data / "AssetIndex.json", index);
        require(missing.load(context, user).status == PlayerStartupStatus::InvalidAssetIndex, "Project isolation failed");
        require(missing.load(context, data / "Logs").status == PlayerStartupStatus::UserDataUnavailable, "Package writable root accepted");
        sentwin::core::ProjectContext readonly;
        readonly.runtime_read_only = true;
        std::string error;
        require(!readonly.ensure_writable_directories(&error) && !error.empty(), "Readonly bootstrap allowed");
        Scene readonly_scene;
        readonly_scene.set_project_context(readonly);
        const auto forbidden_save = data / "must-not-save.nscene";
        require(!readonly_scene.save_to_file(forbidden_save) && !fs::exists(forbidden_save), "Readonly Scene save allowed");
        // A published input asset, real Jolt gravity/collision, and Runtime mutation
        // run together through the Player host rather than an Editor routing context.
        index["ProjectUuid"] = "project-a";
        index["Assets"].push_back({{"AssetUuid", "player-input"}, {"RelativePath", "Gameplay.ninput"}});
        save(data / "AssetIndex.json", index);
        auto input_asset = sentwin::assets::make_default_input_action_asset("player-input");
        std::string input_bytes;
        require(sentwin::assets::InputActionAssetSerializer::serialize_to_utf8(
            make_player_data_context(context, user), input_asset, input_bytes).success(), "Input serialization failed");
        std::ofstream(data / "Gameplay.ninput", std::ios::binary) << input_bytes;
        Scene authoring;
        authoring.create_empty_scene();
        auto& ground = authoring.create_game_object("Ground");
        ground.add_component<TransformComponent>()->local_position().y = -0.5f;
        ground.add_component<BoxColliderComponent>()->set_size({20, 1, 20});
        auto& falling = authoring.create_game_object("Falling Cube");
        falling.add_component<TransformComponent>()->local_position().y = 3;
        falling.add_component<BoxColliderComponent>(); falling.add_component<RigidbodyComponent>();
        const auto falling_id = falling.id();
        auto& spawner = authoring.create_game_object("Runtime Spawner");
        spawner.add_component<TransformComponent>();
        spawner.add_component<sentwin::scene::BehaviorComponent>(
            sentwin::scene::BehaviorTypeId{sentwin::runtime::kSpawnerBehaviorTypeId}, true,
            std::vector<sentwin::scene::SerializedBehaviorProperty>{});
        require(authoring.save_to_file(data / "Scenes/main.nscene"), "Physics test Scene save failed");
        const auto physics_initial = files(package);
        Backend backend; sentwin::input::InputSystem system(backend);
        PlayerSceneSession physics_player;
        auto input_context = context; input_context.input_asset_uuid = "player-input";
        require(physics_player.load(input_context, user).success(), "Physics Player load failed");
        require(physics_player.start(system).success(), "Physics Player start failed");
        auto host_frame = [&](float delta) {
            system.begin_input_frame(); system.poll_platform_input(); system.publish_device_snapshot();
            physics_player.tick(system.device_snapshot(), delta, 800, 600); system.end_input_frame();
        };
        backend.state.set_window_focused(true);
        backend.state.set_key(sentwin::input::SenTwinKey::W, true);
        host_frame(1.0f / 60.0f);
        require(system.router().last_frame().runtime_allowed && !system.router().last_frame().editor_shortcuts_allowed &&
            !system.router().last_frame().scene_camera_allowed, "Player borrowed Editor input routing");
        const auto* move = system.actions().find_by_name("Move");
        require(move && move->axis2d.y > 0.9f, "Project .ninput WASD Binding did not evaluate");
        require(physics_player.object_count() > authoring.game_objects().size(), "Runtime Spawner did not commit creation");
        backend.locked = backend.captured = true;
        const auto input_generation = system.router().input_generation();
        backend.state.set_window_focused(false); host_frame(1.0f / 60.0f);
        require(!backend.locked && !backend.captured && !system.router().last_frame().runtime_allowed &&
            system.router().input_generation() > input_generation, "Focus loss did not release capture/input generation");
        require(!system.router().last_frame().runtime.key_down(sentwin::input::SenTwinKey::W), "Focus loss stuck W");
        move = system.actions().find_by_name("Move");
        require(move && move->axis2d == sentwin::input::InputVector2{}, "Focus loss did not clear Gameplay Action value");
        backend.state.set_window_focused(true); backend.set_cursor_locked(true);
        host_frame(1.0f / 60.0f);
        require(backend.locked && system.router().last_frame().runtime_allowed, "Explicit recapture after focus recovery failed");
        for (int frame = 0; frame < 150; ++frame) host_frame(1.0f / 60.0f);
        const auto pose = physics_player.local_transform(falling_id);
        require(pose && pose->position.y > 0.35f && pose->position.y < 0.65f,
            "Jolt gravity/collision did not settle Cube on Static ground");
        require(physics_player.contact_event_count() > 0, "Player did not collect collision events");
        require(backend.polls == 153, "Host polled platform events more than once per frame");
        const auto created = physics_player.create_runtime_game_object({"Runtime child"});
        require(created.result.success() && !physics_player.local_transform(created.game_object_id), "Creation did not stay deferred");
        host_frame(1.0f / 60.0f);
        require(physics_player.local_transform(created.game_object_id).has_value(), "Runtime creation did not commit");
        auto& runtime_scene=physics_player.render_scene();
        require(runtime_scene.add_component(created.game_object_id,ComponentType::PointLight).success() &&
            runtime_scene.add_component(created.game_object_id,ComponentType::SpotLight).success(),"Runtime-created owner accepts registered lights");
        const auto created_light=sentwin::runtime::read_scene_runtime_light(runtime_scene,{created.game_object_id,ComponentType::PointLight});
        require(bool(created_light),"Runtime-created light binds stable identity");
        sentwin::runtime::RuntimeMutationRequest light_change;
        light_change.kind=sentwin::runtime::RuntimeMutationRequest::Kind::SetValue;
        light_change.target_id=created.game_object_id; light_change.component_type=ComponentType::PointLight;
        light_change.property_id=static_cast<std::uint32_t>(sentwin::scene::ComponentPropertyId::PointLightIntensity);
        light_change.component_identity=created_light->identity.component; light_change.scene_scope=created_light->identity.scene_scope;
        light_change.play_session_generation=sentwin::runtime::PlaySessionGeneration{physics_player.play_session_generation()};
        light_change.runtime_epoch=sentwin::runtime::RuntimeEpoch{physics_player.runtime_epoch()};
        light_change.value=sentwin::scene::ComponentPropertyValue{2.f};
        require(physics_player.submit_runtime_mutation(light_change).success(),"Runtime-created light update enqueues");
        host_frame(1.f/60);
        require(runtime_scene.game_object(created.game_object_id)->component<sentwin::scene::PointLightComponent>()->data().intensity==2,
            "Runtime-created light uses actual Property Registry");
        sentwin::runtime::RuntimeMutationRequest removal;
        removal.kind = sentwin::runtime::RuntimeMutationRequest::Kind::RemoveGameObject;
        removal.target_id = created.game_object_id;
        removal.play_session_generation = sentwin::runtime::PlaySessionGeneration{physics_player.play_session_generation()};
        removal.runtime_epoch = sentwin::runtime::RuntimeEpoch{physics_player.runtime_epoch()};
        auto expired_removal = removal;
        expired_removal.runtime_epoch = sentwin::runtime::RuntimeEpoch{physics_player.runtime_epoch() + 1};
        require(!physics_player.submit_runtime_mutation(expired_removal).success(), "Expired Player mutation accepted");
        require(physics_player.submit_runtime_mutation(removal).success(), "Runtime removal did not enqueue");
        host_frame(1.0f / 60.0f);
        require(!physics_player.local_transform(created.game_object_id), "Runtime removal did not commit");
        require(!sentwin::runtime::read_scene_runtime_light(runtime_scene,created_light->identity),"Deleted runtime light rejects old token");
        physics_player.shutdown(); physics_player.shutdown();
        require(!backend.locked && !backend.captured && physics_player.object_count() == 0,
            "Shutdown retained runtime objects or mouse capture");
        require(files(package) == physics_initial, "Runtime physics/mutations changed package files");
        // Fault injection at the Scene write boundary exercises the real Player
        // tick, not just the shared bridge. A simulated pose must not be silently
        // lost, nor may the failed frame continue into Update/contact dispatch.
        PlayerSceneSession rejected_pose;
        require(rejected_pose.load(input_context, user).success(), "Write-back failure Player load failed");
        // Keep this fault isolated from FixedUpdate's Start/creation mutation.
        rejected_pose.render_scene().game_object(spawner.id())->component<sentwin::scene::BehaviorComponent>()->set_enabled(false);
        require(rejected_pose.start().success(), "Write-back failure Player start failed");
        auto rejected_session_request = removal;
        rejected_session_request.target_id = falling_id;
        rejected_session_request.play_session_generation = sentwin::runtime::PlaySessionGeneration{rejected_pose.play_session_generation()};
        rejected_session_request.runtime_epoch = sentwin::runtime::RuntimeEpoch{rejected_pose.runtime_epoch()};
        rejected_pose.render_scene().begin_stop_runtime(rejected_pose.runtime_epoch() + 1);
        bool write_back_rejected = false;
        try {
            rejected_pose.tick(backend.state, 1.0f / 60.0f, 800, 600);
        } catch (const std::runtime_error& failure) {
            write_back_rejected = std::string_view(failure.what()).find("pose write-back failed") != std::string_view::npos;
        }
        require(write_back_rejected && rejected_pose.completed_physics_steps() == 1 &&
            rejected_pose.object_count() == authoring.game_objects().size() &&
            rejected_pose.render_scene().runtime_tick_count() == 0,
            "Player must surface write-back failure without continuing the Scene frame");
        rejected_pose.shutdown(); rejected_pose.shutdown();
        require(!rejected_pose.running() && rejected_pose.object_count() == 0,
            "Player shutdown after a partial fixed-step failure retained state");
        require(rejected_pose.load(input_context, user).success() && rejected_pose.start().success(),
            "Player could not start a new Scene after failed-frame cleanup");
        require(!rejected_pose.submit_runtime_mutation(rejected_session_request).success() &&
            rejected_pose.local_transform(falling_id).has_value(),
            "Failed-frame restart accepted the previous Play Session request");
        rejected_pose.shutdown();
#ifdef SENTWIN_PLAYER_TEST_DOTNET
        if (argc > 1 && std::string_view(argv[1]) == "--managed") {
            std::cout << "Player managed lifecycle: staging private runtime, compiling and executing real C#\n";
            const auto managed = data / "Managed";
            fs::create_directories(managed);
            fs::create_directories(data / "DotNet/shared/Microsoft.NETCore.App");
            fs::create_directories(data / "DotNet/host/fxr");
            const fs::path runtime_source(SENTWIN_PLAYER_TEST_RUNTIME), fxr_source(SENTWIN_PLAYER_TEST_FXR);
            fs::copy(runtime_source, data / "DotNet/shared/Microsoft.NETCore.App" / runtime_source.filename(),
                fs::copy_options::recursive);
            fs::copy(fxr_source, data / "DotNet/host/fxr" / fxr_source.filename(), fs::copy_options::recursive);
            for (const auto* name : {"SenTwin.ScriptCore.dll", "SenTwin.ScriptHost.dll", "SenTwin.ScriptHost.runtimeconfig.json", "SenTwin.ScriptHost.deps.json"})
                fs::copy_file(fs::path(SENTWIN_PLAYER_TEST_MANAGED) / name, managed / name);
            const auto compile_project = fixture.root / "CompilationProject";
            fs::create_directories(compile_project / "Assets");
            const auto assemblies = compile_project / "Library/ScriptAssemblies";
            const auto source = compile_project / "Assets/PlayerProbe.cs";
            std::ofstream(source) << R"cs(
using System;
using SenTwin.ScriptCore;
[ScriptTypeId("player.probe")]
public sealed class Probe : SenTwinBehaviour {
    private PointLight _point; private SpotLight _spot; private int _updates;
    public override void Awake() {
        var sceneStatus=SceneManager.Status;
        if(SceneManager.ActiveSceneUuid!=sceneStatus.ActiveSceneUuid || string.IsNullOrEmpty(sceneStatus.ActiveSceneUuid))
            throw new Exception("Scene gateway used an incorrect active identity");
        if(SceneManager.GetStatus(new(ulong.MaxValue)).Code!=SceneSwitchCode.RequestUnavailable ||
            SceneManager.Cancel(new(ulong.MaxValue)).Code!=SceneSwitchCode.CancellationRejected ||
            SceneManager.Status.RequestId!=sceneStatus.RequestId)
            throw new Exception("Unknown RequestId affected the active request");
        var repeated=SceneManager.RequestSwitch(sceneStatus.ActiveSceneUuid);
        if(sceneStatus.Phase==SceneSwitchPhase.Committing
            ? repeated.Code!=SceneSwitchCode.Reused || repeated.RequestId!=sceneStatus.RequestId
            : repeated.Code!=SceneSwitchCode.NoChange)
            throw new Exception("Callback request bypassed reuse/NoChange");
        _ = Input.ReadVector2("Gameplay/Move");
        _point=GameObject.PointLight; _spot=GameObject.SpotLight;
        _point.Color=new(1,0,0); _point.Range=9;
        _spot.Color=new(0,0,1); _spot.SetAngles(10,60); _spot.InnerSpotAngle=25; _spot.OuterSpotAngle=70;
        if(_spot.InnerSpotAngle!=25 || _spot.OuterSpotAngle!=70)throw new Exception("Queued cone reads lost writes");
        bool rejected=false;try{_spot.SetAngles(80,20);}catch(SenTwinApiException){rejected=true;}
        if(!rejected)throw new Exception("Invalid native cone accepted");
        Debug.Log("player.awake");
    }
    public override void Start() { Debug.Log("player.start"); }
    public override void FixedUpdate() { Debug.Log("player.fixed"); }
    public override void Update() {
        _ = Input.ReadVector2("Gameplay/Move"); ++_updates;
        _point.Intensity=2+_updates*.1f; _spot.Intensity=3+_updates*.1f;
        Debug.Log("player.update");
    }
    public override void OnCollisionEnter(Collision collision) { Debug.Log("player.collision"); }
    public override void OnDisable() { Debug.Log("player.disable"); }
    public override void OnDestroy() { Debug.Log("player.destroy"); }
}
[ScriptTypeId("player.failure")]
public sealed class Failure : SenTwinBehaviour {
    public override void Update() { Debug.Log("player.failure"); throw new Exception("isolated player probe"); }
}
)cs";
            const auto request = fixture.root / "compile.json";
            save(request, {{"projectUuid", context.project_uuid}, {"projectRoot", sentwin::core::path_to_utf8(compile_project)},
                {"sources", Json::array({{{"assetUuid", "player-probe"}, {"path", sentwin::core::path_to_utf8(source)}}})},
                {"scriptCoreAssemblyPath", sentwin::core::path_to_utf8(managed / "SenTwin.ScriptCore.dll")},
                {"outputDirectory", sentwin::core::path_to_utf8(assemblies)}, {"requestGeneration", 1}, {"buildConfiguration", "Debug"}});
            const fs::path dotnet(SENTWIN_PLAYER_TEST_DOTNET), compiler(SENTWIN_PLAYER_TEST_COMPILER);
            std::wstring command = L"\"" + dotnet.wstring() + L"\" \"" + compiler.wstring() + L"\" \"" + request.wstring() + L"\"";
            STARTUPINFOW startup{}; startup.cb = sizeof(startup); PROCESS_INFORMATION process{};
            require(CreateProcessW(dotnet.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                nullptr, fixture.root.c_str(), &startup, &process), "Managed Player compiler launch failed");
            const auto wait = WaitForSingleObject(process.hProcess, 30000);
            DWORD code = 1; GetExitCodeProcess(process.hProcess, &code);
            if (wait != WAIT_OBJECT_0) { TerminateProcess(process.hProcess, 1); WaitForSingleObject(process.hProcess, 5000); }
            CloseHandle(process.hThread); CloseHandle(process.hProcess);
            require(wait == WAIT_OBJECT_0 && code == 0, "Managed Player compilation failed");
            for (const auto* name : {"ProjectScripts.dll", "ProjectScripts.pdb", "ScriptManifest.json"})
                fs::copy_file(assemblies / name, managed / name);
            falling.add_component<sentwin::scene::ScriptComponent>("player-probe", "player.probe");
            falling.add_component<sentwin::scene::PointLightComponent>();
            falling.add_component<sentwin::scene::SpotLightComponent>();
            auto& failure = authoring.create_game_object("Failing Script");
            failure.add_component<TransformComponent>();
            failure.add_component<sentwin::scene::ScriptComponent>("player-probe", "player.failure");
            require(authoring.save_to_file(data / "Scenes/main.nscene"), "Managed Scene save failed");
            auto script_context = input_context;
            script_context.dotnet_runtime_version = SENTWIN_PLAYER_TEST_RUNTIME_VERSION;
            script_context.script_generation = 1;
            script_context.script_assembly_path = "Managed/ProjectScripts.dll";
            script_context.script_manifest_path = "Managed/ScriptManifest.json";
            std::map<std::string, unsigned> callbacks;
            std::vector<std::string> callback_order;
            PlayerSceneSession* callback_session=nullptr;
            bool callback_commit_rejected=true;unsigned callback_commit_attempts=0;
            sentwin::core::ResourceCommitBudget callback_budget;
            sentwin::runtime::set_native_managed_log_handler([&](std::uint32_t, std::string_view message) {
                ++callbacks[std::string(message)]; callback_order.emplace_back(message);
                if(callback_session && (message=="player.update" || message=="player.collision")) {
                    const auto active=callback_session->active_scene_uuid();
                    const auto phase=callback_session->scene_switch_status();
                    {sentwin::core::CommitFrameBinding binding(callback_budget,++callback_commit_attempts);
                     callback_session->advance_scene_switch_at_frame_boundary();}
                    callback_commit_rejected &= callback_session->active_scene_uuid()==active &&
                        callback_session->scene_switch_status().required_data_ready==phase.required_data_ready;
                }
            });
            struct ClearLogs { ~ClearLogs() { sentwin::runtime::set_native_managed_log_handler({}); } } clear_logs;
            script_context.scenes.push_back({"second-script-scene","Scenes/Second.scene",true});
            auto two_index=index;two_index["Assets"].push_back({{"AssetUuid","second-script-scene"},{"RelativePath","Scenes/Second.scene"}});
            fs::copy_file(data/"Scenes/main.nscene",data/"Scenes/Second.scene");save(data/"AssetIndex.json",two_index);
            PlayerSceneSession scripted;
            callback_session=&scripted;
            require(scripted.load(script_context, user).success(), "Managed Player Scene load failed");
            const auto started = scripted.start(system);
            if (!started.success()) throw std::runtime_error("Managed Player start: " + started.message);
            const auto managed_package=files(package);
            require(callbacks["player.awake"] == 1, "Managed Awake did not receive valid Input Snapshot");
            auto script_tick = [&](float delta) {
                system.begin_input_frame(); system.publish_device_snapshot();
                scripted.tick(system.device_snapshot(), delta, 800, 600); system.end_input_frame();
            };
            script_tick(1.0f / 60.0f);
            require(callbacks["player.start"] == 1 && callbacks["player.update"] == 1 && callbacks["player.fixed"] == 1,
                "Managed Start/FixedUpdate/Update lifecycle incorrect");
            const auto intensity=[&]{return scripted.render_scene().game_object(falling_id)->component<sentwin::scene::PointLightComponent>()->data().intensity;};
            require(std::abs(intensity()-2.1f)<1.e-5f &&
                scripted.render_scene().game_object(falling_id)->component<sentwin::scene::SpotLightComponent>()->data().inner_spot_angle==25 &&
                scripted.render_scene().game_object(falling_id)->component<sentwin::scene::SpotLightComponent>()->data().outer_spot_angle==70,
                "Packaged Player executes managed light changes through real Native bridge and MutationQueue");
            scripted.pause_runtime(); script_tick(1.0f);
            require(callbacks["player.update"] == 1 && std::abs(intensity()-2.1f)<1.e-5f, "Pause advanced Managed Update/light values");
            scripted.step_runtime(); script_tick(1.0f);
            require(callbacks["player.update"] == 2 && callbacks["player.fixed"] == 2 && std::abs(intensity()-2.2f)<1.e-5f,
                "Step advances managed light values exactly once");
            scripted.resume_runtime();
            for (int frame = 0; frame < 150; ++frame) script_tick(1.0f / 60.0f);
            require(callbacks["player.failure"] == 1 && callbacks["player.update"] == 152,
                "Failing script was not isolated from remaining scripts");
            require(callbacks["player.collision"] >= 1, "Jolt event did not reach Managed collision callback");
            // Real private C# Host, one published A/B package, no host teardown
            // between scenes. A exit callbacks must precede B Awake and Start.
            const auto lifecycle_before=callback_order.size();
            sentwin::core::ResourceCommitBudget switch_budget;uint64_t boundary_frame=0;
            unsigned expected=1;
            for(const auto& target:{std::string("second-script-scene"),script_context.startup_scene_uuid}) {
                scripted.request_scene_switch(target);
                const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);
                while(scripted.scene_switch_status().phase!=SceneSwitchPhase::AwaitingCommit) {
                    require(std::chrono::steady_clock::now()<deadline,"Managed preparation timeout");std::this_thread::yield();
                }
                const auto still_active=scripted.active_scene_uuid();script_tick(1.f/60);
                require(scripted.active_scene_uuid()==still_active&&!scripted.scene_switch_status().required_data_ready&&callback_commit_rejected,
                    "Script/collision callback advanced an unsafe Scene commit");
                while(!scripted.scene_switch_status().committed()) {
                    require(std::chrono::steady_clock::now()<deadline,"Managed Scene switch timeout");
                    {sentwin::core::CommitFrameBinding binding(switch_budget,++boundary_frame);scripted.advance_scene_switch_at_frame_boundary();}
                    const auto status=scripted.scene_switch_status();
                    if(status.phase==SceneSwitchPhase::Failed||status.phase==SceneSwitchPhase::FailedAfterCommit)
                        throw std::runtime_error("Managed Scene switch: "+status.message);
                    std::this_thread::yield();
                }
                ++expected;script_tick(1.f/60);
                require(callbacks["player.awake"]==expected&&callbacks["player.start"]==expected&&callbacks["player.disable"]==expected-1&&callbacks["player.destroy"]==expected-1,
                    "C# initialization or teardown duplicated across switch");
                require(scripted.runtime_identity().consistent&&scripted.active_scene_uuid()==target,"Managed switch still used Startup Scene");
            }
            std::vector<std::string> lifecycle;
            for(std::size_t n=lifecycle_before;n<callback_order.size();++n) {
                const auto& event=callback_order[n];
                if(event=="player.awake"||event=="player.start"||event=="player.disable"||event=="player.destroy")lifecycle.push_back(event);
            }
            const std::vector<std::string> one{"player.disable","player.destroy","player.awake","player.start"};
            require(lifecycle.size()==8,"C# switch lifecycle event count");
            for(unsigned generation=0;generation<2;++generation)for(unsigned phase=0;phase<4;++phase)
                require(lifecycle[generation*4+phase]==one[phase],"C# callback order across Scene boundary");
            removal.target_id = falling_id;
            removal.play_session_generation = sentwin::runtime::PlaySessionGeneration{scripted.play_session_generation()};
            removal.runtime_epoch = sentwin::runtime::RuntimeEpoch{scripted.runtime_epoch()};
            require(scripted.submit_runtime_mutation(removal).success(), "Managed object removal did not enqueue");
            script_tick(1.0f / 60.0f);
            require(!scripted.local_transform(falling_id) && callbacks["player.update"] == 156 &&
                callbacks["player.disable"] == 3 && callbacks["player.destroy"] == 3,
                "Deleted script object continued updating or did not destroy safely");
            require(callback_commit_attempts>0&&callback_commit_rejected,"No guarded callback attempts");
            callback_session=nullptr;
            scripted.shutdown(); scripted.shutdown();
            require(files(package)==managed_package,"Managed light changes must not write published Scene/Prefab/settings");
            require(callbacks["player.disable"] == 3 && callbacks["player.destroy"] == 3,
                "Managed teardown callbacks missing or duplicated");
        }
#endif
        std::cout << "Player Scene lifecycle, UUID, corruption, version, project isolation, read-only and shutdown checks passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
