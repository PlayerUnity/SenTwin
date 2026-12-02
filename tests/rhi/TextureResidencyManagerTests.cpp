#include "../../src/rhi/vulkan/TextureResidencyManager.h"
#include "../../src/core/ResourceCommitBudget.h"
#include "../../src/assets/texture/DefaultTextureAssets.h"
#include "../../src/core/FrameDiagnostics.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <thread>
#include <latch>

using namespace sentwin::assets;
using namespace sentwin::rhi::vulkan;

namespace {

bool require(bool value, const std::string& message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

std::shared_ptr<TextureAsset> texture(
    std::string uuid,
    uint32_t mip_count = 3) {
    auto result = std::make_shared<TextureAsset>();
    result->handle.uuid = std::move(uuid);
    result->name = "Residency Texture";
    result->format = PixelFormat::Rgba8Srgb;
    result->color_space = ColorSpace::Srgb;
    result->width = result->height = 4;
    result->mip_count = mip_count;
    uint64_t offset = 0;
    for (uint32_t mip = 0; mip < mip_count; ++mip) {
        const uint32_t size = std::max(1u, 4u >> mip);
        const uint64_t bytes = size * size * 4;
        result->mip_levels.push_back(
            {size, size, 1, 0, mip, offset, bytes});
        result->data.resize(offset + bytes, std::byte{0xff});
        offset += bytes;
    }
    return result;
}

bool wait_ready(TextureResidencyManager& manager) {
    for (int attempt = 0; attempt < 100; ++attempt) {
        manager.update();
        if (!manager.take_ready_uploads().empty()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

bool commit_regressions(const std::filesystem::path& artifact,const std::shared_ptr<TextureAsset>& source){
    using namespace sentwin::core;
    bool ok=true;auto gate=std::make_shared<ResourceWorkAdmission>();
    std::latch entered(1),release(1);std::atomic<int> reads=0;
    TextureResidencyManager manager(1024*1024,300,4096,gate,[&](const auto&,auto& asset,auto*){
        ++reads;entered.count_down();release.wait();asset=*source;return true;});
    manager.begin_frame(1);
    uint64_t expected_bytes=0;
    for(int i=0;i<16;++i){auto decoded=texture(i==0?"commit-z-first":"commit-a-"+std::to_string(i));expected_bytes+=decoded->data.capacity();
        manager.register_decoded({decoded->handle.uuid,3,"decoded",1},artifact,decoded);}
    const TextureResidencyKey key{source->handle.uuid,3,"awaiting",1};
    ok&=require(manager.request(key,artifact)&&reads==0&&manager.find(key.uuid)->state==TextureResidencyState::Queued,
        "Commit congestion started another texture decoder");
    ok&=require(manager.statistics().commit_backpressured==1&&manager.statistics().awaiting_commit_bytes==expected_bytes,"Ready memory/backpressure accounting");
    auto first=manager.take_ready_uploads(1);ok&=require(first.size()==1&&first[0].key.uuid=="commit-z-first","single dequeue/FIFO boundary, not UUID order");
    manager.mark_uploading(first[0].key,first[0].generation);
    manager.mark_resident(first[0].key,first[0].asset->data.size(),3,first[0].generation);
    manager.update();entered.wait();release.count_down();
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
    while(gate->statistics().running&&std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
    ResourceCommitBudget budget;
    {CommitFrameBinding frame(budget,1);budget.finish(CommitLane::Preview,CommitReason::PreviewAccept,0,3);
        manager.update();ok&=require(manager.find(key.uuid)->state!=TextureResidencyState::ReadyForUpload,
            "Ready future bypassed shared completion budget");
        ok&=require(manager.statistics().awaiting_commit_count==16&&gate->statistics().reserved_working_bytes>0,"Deferred future lost its result charge");}
    {CommitFrameBinding frame(budget,2);
        while(manager.find(key.uuid)->state!=TextureResidencyState::ReadyForUpload&&std::chrono::steady_clock::now()<deadline){manager.update();std::this_thread::yield();}
        ok&=require(manager.find(key.uuid)->state==TextureResidencyState::ReadyForUpload&&reads==1,"Deferred result must progress without decoding again");
        budget.finish(CommitLane::Model,CommitReason::ModelPublish,0,20);manager.invalidate(key.uuid);
        ok&=require(!manager.find(key.uuid)&&manager.debug_validate(),"Invalidation must release an uncommitted generation under exhausted budget");}
    auto old=manager.find(first[0].key.uuid)->generation;manager.invalidate(first[0].key.uuid);
    ok&=require(!manager.mark_resident(first[0].key,84,3,old),"Old generation republished");
    manager.clear();ok&=require(manager.statistics().awaiting_commit_bytes==0&&gate->statistics().outstanding==0&&manager.debug_validate(),"Clear/drain leaked budget accounting");
    return ok;
}

bool admission_regressions(const std::filesystem::path& artifact,const std::shared_ptr<TextureAsset>& source) {
    using namespace sentwin::core;
    bool ok=true;ResourceWorkLimits limits;limits.total=limits.cpu=limits.io=1;limits.outstanding[1]=2;
    auto gate=std::make_shared<ResourceWorkAdmission>(limits);
    ResourceWorkSpec blocker_spec;blocker_spec.kind=ResourceWorkKind::ModelRead;
    auto blocker=gate->request(blocker_spec);auto blocker_permit=blocker->try_start();
    std::latch entered(1),release(1);std::atomic<int> reads=0;
    TextureResidencyManager manager(1024*1024,0,4096,gate,[&](const auto&,auto& asset,auto*){
        if(++reads==1){entered.count_down();release.wait();}asset=*source;return true;});
    TextureResidencyKey key{source->handle.uuid,3,"admission-old",1};
    manager.begin_frame(1);ok&=require(manager.request(key,artifact),"admission queue accepted");
    const auto old_generation=manager.find(key.uuid)->generation;
    for(int i=0;i<2000;++i){manager.request(key,artifact);manager.touch(key.uuid);manager.update();}
    ok&=require(reads==0&&gate->statistics().queued==1&&manager.statistics().queued_jobs==1&&manager.debug_validate(),
        "queued texture created threads, duplicates or invalid state");
    blocker_permit.finish();blocker.reset();manager.update();entered.wait();
    manager.invalidate(key.uuid);key.content_hash="admission-new";manager.request(key,artifact);
    ok&=require(reads==1&&gate->statistics().running==1&&manager.find(key.uuid)->state==TextureResidencyState::Queued,
        "cancelled running read returned permit early");
    release.count_down();
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    while((manager.find(key.uuid)->state!=TextureResidencyState::ReadyForUpload||manager.statistics().cancellation_requested_jobs)&&
        std::chrono::steady_clock::now()<deadline){manager.update();std::this_thread::yield();}
    auto current=manager.find(key.uuid);
    ok&=require(reads==2&&current->generation!=old_generation&&current->state==TextureResidencyState::ReadyForUpload,
        "new generation not published exactly once");
    ok&=require(gate->statistics().running==0&&gate->statistics().reserved_working_bytes>0,"ready output lost accounting");
    manager.mark_uploading(key);manager.mark_resident(key,source->data.size(),source->mip_count);
    ok&=require(gate->statistics().outstanding==0,"completed upload did not transfer staging ownership");
    blocker=gate->request(blocker_spec);blocker_permit=blocker->try_start();manager.invalidate(key.uuid);manager.request(key,artifact);
    manager.begin_frame(10);manager.update();
    ok&=require(gate->statistics().queued==0&&manager.find(key.uuid)->state==TextureResidencyState::Unloaded,
        "queued no-consumer cancellation did not withdraw immediately");
    manager.request(key,artifact);manager.clear();
    ok&=require(manager.debug_validate()&&gate->statistics().category_outstanding[1]==0,"Project close did not cancel queued entries");
    blocker_permit.finish();blocker.reset();
    TextureResidencyManager throwing(1024*1024,0,4096,gate,[](const auto&,auto&,auto*)->bool{throw std::runtime_error("controlled decoder failure");});
    throwing.request(key,artifact);const auto failed_deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    while(throwing.find(key.uuid)->state!=TextureResidencyState::Failed&&std::chrono::steady_clock::now()<failed_deadline){throwing.update();std::this_thread::yield();}
    ok&=require(throwing.find(key.uuid)->state==TextureResidencyState::Failed&&gate->statistics().outstanding==0,"decoder exception leaked permit/result lease");
    const auto grants=gate->statistics().grants;
    for(int i=0;i<2000;++i)throwing.request(key,artifact);
    ok&=require(gate->statistics().grants==grants,"failed texture queries scheduled retries");
    gate->close();
    return ok;
}

bool maintenance_regressions(const std::filesystem::path& artifact, const std::shared_ptr<TextureAsset>& source) {
    bool ok = true;
    namespace fd = sentwin::core::diagnostics;
    const auto visit = [](fd::Counter c) { return fd::state.counters[size_t(c)]; };
    TextureResidencyManager history;
    for (int i = 0; i < 2048; ++i) {
        auto asset = texture("texture:history:" + std::to_string(i), 1);
        TextureResidencyKey key{asset->handle.uuid, 1, "history", 0};
        history.register_decoded(key, {}, asset);
        ok &= require(history.mark_uploading(key) && history.mark_resident(key, 64, 1), "History setup");
    }
    {
        fd::Frame frame(true, nullptr);
        for (uint64_t i = 1; i < 100; ++i) {
            history.begin_frame(i); history.update(); history.take_ready_uploads(); history.collect_evictions(); history.statistics();
        }
        ok &= require(visit(fd::Counter::TextureResetVisit) == 0 && visit(fd::Counter::TextureUpdateVisit) == 0 &&
            visit(fd::Counter::TextureReadyVisit) == 0 && visit(fd::Counter::TextureBudgetVisit) == 0 &&
            visit(fd::Counter::TextureStatisticsVisit) == 0, "Idle maintenance swept historical textures");
        ok &= require(history.touch("texture:history:2047") && visit(fd::Counter::TextureLookupVisit) == 1,
            "UUID lookup visited history instead of indexed lookup");
    }
    ok &= require(history.statistics().resident_bytes == 2048 * 64 && history.debug_validate(), "Incremental history bytes/state mismatch");
    history.touch("texture:history:2047");
    ok &= require(history.find("texture:history:2047")->reference_count == 2, "Shared consumers not counted");
    history.begin_frame(100); history.touch("texture:history:2047");
    ok &= require(history.statistics().reference_count == 1, "One deleted consumer cleared the other or retained stale references");
    history.begin_frame(101);
    ok &= require(history.statistics().reference_count == 0 && history.debug_validate(), "Lazy frame references did not expire");

    TextureResidencyManager budget(0, 0);
    for (int i = 0; i < 200; ++i) {
        auto asset = texture("texture:budget:" + std::to_string(1000+i), 1); TextureResidencyKey key{asset->handle.uuid, 1, {}, 0};
        budget.register_decoded(key, {}, asset); budget.mark_uploading(key); budget.mark_resident(key, 64, 1);
    }
    budget.begin_frame(2);
    for (int i = 0; i < 80; ++i) budget.touch("texture:budget:" + std::to_string(1000+i));
    uint64_t evicted = 0;
    for (int pass = 0; pass < 40; ++pass) {
        fd::Frame frame(true, nullptr); auto requests = budget.collect_evictions();
        ok &= require(visit(fd::Counter::TextureBudgetVisit) <= 64 && requests.size() <= 16, "Budget checks/admissions unbounded");
        for (const auto& request : requests) { ok &= require(budget.complete_eviction(request, 0), "Budget completion"); ++evicted; }
    }
    ok &= require(evicted == 120 && budget.statistics().resident_bytes == 80 * 64 && budget.debug_validate(),
        "Referenced prefix starved unreferenced budget candidates");

    TextureResidencyManager capped(1024*1024, 2, 8);
    for (int i = 0; i < 40; ++i) {
        auto asset = texture("texture:metadata:" + std::to_string(i), 1); TextureResidencyKey key{asset->handle.uuid, 1, {}, 0};
        capped.register_decoded(key, {}, asset); capped.mark_uploading(key); capped.mark_resident(key, 64, 1);
    }
    capped.begin_frame(1);
    ok &= require(capped.collect_evictions().empty(), "Metadata cap ignored cooldown and thrashed new textures");
    capped.begin_frame(3); capped.touch("texture:metadata:0");
    for (int pass = 0; pass < 100; ++pass) {
        auto requests = capped.collect_evictions(); for (const auto& request : requests) capped.complete_eviction(request, 0);
    }
    ok &= require(capped.statistics().entry_count <= 8 && capped.find("texture:metadata:0")->state == TextureResidencyState::Resident &&
        capped.debug_validate(), "Cold metadata did not converge to soft cap or live texture was evicted");

    TextureResidencyManager pending;
    const TextureResidencyKey key{source->handle.uuid, 1, "same-key", uint32_t(source->format)};
    pending.begin_frame(1); pending.request(key, artifact);
    const auto old = pending.find(key.uuid)->generation;
    pending.invalidate(key.uuid); // detach, not a synchronous join/publish
    pending.register_decoded(key, artifact, source);
    const auto fresh = pending.find(key.uuid)->generation;
    pending.mark_uploading(key, fresh);
    ok &= require(fresh != old && !pending.mark_resident(key, 999, 1, old) &&
        !pending.mark_upload_failed(key, "old failure", old), "Same-key old completion corrupted replacement");
    pending.cancel_all();
    ok &= require(pending.find(key.uuid)->generation == fresh && pending.mark_resident(key, 84, 3, fresh) &&
        pending.debug_validate(), "Cancelled disk result published over fresh texture");
    // Scene A -> empty B -> A: warm project residency is not active demand;
    // another visible consumer (Preview/UI) can keep it used independently.
    for (uint64_t frame = 2; frame < 14; ++frame) {
        pending.begin_frame(frame); if (frame >= 8) pending.touch(key.uuid);
        pending.update(); pending.statistics();
        ok &= require(pending.statistics().reference_count == (frame >= 8 ? 1 : 0) && pending.debug_validate(), "Scene/Preview demand isolation");
    }
    pending.invalidate(key.uuid);ok&=require(pending.request(key, artifact),"Reusable drain permanently closed Texture admission");pending.begin_frame(100);
    pending.update();pending.cancel_all();
    ok &= require(pending.find(key.uuid) && pending.find(key.uuid)->state == TextureResidencyState::Unloaded && pending.statistics().pending_count == 0 &&
        pending.debug_validate(), "No-demand cancelled disk job resurrected after Scene switch");
    pending.clear(); history.clear();
    ok &= require(history.statistics().entry_count == 0 && history.statistics().resident_bytes == 0 && history.debug_validate(), "Clear counters");
    std::cout << "TEXTURE_MAINTENANCE History=2048 IdleVisits=0 LookupVisits=1 BudgetChecks<=64 Ready<=16 MetadataCap=8 passed=" << ok << '\n';
    return ok;
}

} // namespace

int main() {
    bool passed = true;
    using sentwin::assets::ColorSpace;
    using sentwin::assets::DefaultTextureKind;
    const auto base =
        sentwin::assets::create_default_texture_asset(
            DefaultTextureKind::BaseColor);
    const auto normal =
        sentwin::assets::create_default_texture_asset(
            DefaultTextureKind::Normal);
    const auto metallic =
        sentwin::assets::create_default_texture_asset(
            DefaultTextureKind::Metallic);
    const auto roughness =
        sentwin::assets::create_default_texture_asset(
            DefaultTextureKind::Roughness);
    const auto occlusion =
        sentwin::assets::create_default_texture_asset(
            DefaultTextureKind::Occlusion);
    const auto emissive =
        sentwin::assets::create_default_texture_asset(
            DefaultTextureKind::Emissive);
    passed &= require(
        base->validate() && normal->validate() &&
            metallic->validate() && roughness->validate() &&
            occlusion->validate() && emissive->validate() &&
            base->color_space == ColorSpace::Srgb &&
            emissive->color_space == ColorSpace::Srgb &&
            normal->color_space == ColorSpace::Linear &&
            metallic->color_space == ColorSpace::Linear &&
            roughness->color_space == ColorSpace::Linear &&
            occlusion->color_space == ColorSpace::Linear &&
            std::to_integer<uint8_t>(normal->data[0]) == 128 &&
            std::to_integer<uint8_t>(normal->data[2]) == 255 &&
            std::to_integer<uint8_t>(emissive->data[0]) == 0,
        "Semantic default Texture assets are invalid");
    std::string error;
    const auto root = std::filesystem::temp_directory_path() /
        "sentwin_texture_residency_tests";
    std::error_code filesystem_error;
    std::filesystem::remove_all(root, filesystem_error);
    std::filesystem::create_directories(root, filesystem_error);
    const auto artifact = root / "texture.texture";
    auto source = texture("texture:test");
    passed &= require(
        ModelArtifactWriter::write(*source, artifact, &error), error);

    const TextureResidencyKey key{
        source->handle.uuid, kTextureArtifactFormatVersion,
        "hash-a", static_cast<uint32_t>(source->format)};
    TextureResidencyManager manager(0, 2);
    manager.begin_frame(1);
    passed &= require(
        manager.request(key, artifact),
        "Texture background request was rejected");
    passed &= require(
        wait_ready(manager),
        "Texture Artifact did not reach ReadyForUpload");
    passed &= require(
        manager.mark_uploading(key),
        "Ready Texture did not enter Uploading");
    passed &= require(
        manager.mark_resident(key, source->data.size(), source->mip_count),
        "Uploading Texture did not enter Resident");
    auto snapshot = manager.find(key.uuid);
    passed &= require(
        snapshot && snapshot->state == TextureResidencyState::Resident &&
            snapshot->resident_mip_count == 3 &&
            !snapshot->pending_upload,
        "Resident Texture statistics are incorrect");

    manager.begin_frame(4);
    auto evictions = manager.collect_evictions();
    passed &= require(
        evictions.size() == 1 &&
            evictions[0].kind ==
                TextureEvictionKind::DropHighestDetailMip,
        "Budget did not evict a high-detail Mip first");
    passed &= require(
        manager.complete_eviction(evictions[0], 20),
        "Mip eviction did not complete");
    passed &= require(manager.find(key.uuid)->generation != evictions[0].generation && manager.debug_validate(),
        "Mip replacement reused a retired Image's descriptor identity");

    for (uint64_t frame = 7; frame < 12; frame += 3) {
        manager.begin_frame(frame);
        evictions = manager.collect_evictions();
        passed &= require(
            !evictions.empty(),
            "Over-budget Texture did not continue eviction");
        for (const auto& eviction : evictions) {
            const uint64_t remaining =
                eviction.kind == TextureEvictionKind::EntireTexture
                ? 0 : eviction.target_resident_mips * 4;
            manager.complete_eviction(eviction, remaining);
        }
    }
    snapshot = manager.find(key.uuid);
    passed &= require(
        snapshot && snapshot->state == TextureResidencyState::Unloaded,
        "Entire Texture eviction did not reach Unloaded");

    passed &= require(
        manager.request(key, artifact) && wait_ready(manager),
        "Evicted Texture did not reload from Artifact");
    manager.invalidate(key.uuid);
    passed &= require(
        !manager.find(key.uuid),
        "Deleted Texture remained in Residency cache");

    const TextureResidencyKey reimported{
        key.uuid, key.artifact_version + 1, "hash-b", key.gpu_format};
    manager.register_decoded(reimported, artifact, source);
    snapshot = manager.find(key.uuid);
    passed &= require(
        snapshot && snapshot->key == reimported,
        "Reimport did not replace the old Texture cache key");
    passed &= require(
        !manager.mark_uploading(key) &&
            !manager.mark_resident(key, source->data.size(), source->mip_count),
        "Expired pre-Reimport upload replaced the current Texture generation");

    TextureResidencyManager missing;
    const TextureResidencyKey missing_key{
        "texture:missing", 3, "missing", 1};
    missing.request(missing_key, root / "missing.texture");
    for (int attempt = 0; attempt < 100; ++attempt) {
        missing.update();
        snapshot = missing.find(missing_key.uuid);
        if (snapshot &&
            snapshot->state == TextureResidencyState::Failed)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    passed &= require(
        snapshot && snapshot->state == TextureResidencyState::Failed,
        "Missing Texture did not enter Failed/default-fallback state");

    manager.clear();
    passed &= require(
        manager.statistics().entry_count == 0,
        "Scene switch/clear retained Texture Residency entries");
    missing.cancel_all();
    missing.clear();

    passed &= admission_regressions(artifact,source);
    passed &= commit_regressions(artifact,source);
    passed &= maintenance_regressions(artifact, source);

    std::filesystem::remove_all(root, filesystem_error);
    return passed ? 0 : 1;
}
