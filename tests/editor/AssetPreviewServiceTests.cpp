#include "editor/preview/AssetPreviewService.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <memory>
#include <string>
#include <thread>

namespace {

using namespace nexus::editor::preview;
using namespace std::chrono_literals;

class TestMetadata final : public IAssetPreviewCpuPayload {
public:
    std::size_t estimated_bytes() const noexcept override { return 24; }
};

class CountingProvider final : public IAssetPreviewProvider {
public:
    explicit CountingProvider(std::size_t bytes = 16) : bytes_(bytes) {}

    AssetPreviewType preview_type() const noexcept override {
        return AssetPreviewType::Texture;
    }
    std::string_view provider_name() const noexcept override {
        return "Counting Provider";
    }
    AssetPreviewCpuResult prepare_cpu(
        const AssetPreviewRequest& request) override {
        ++calls;
        while (blocked.load()) std::this_thread::yield();
        AssetPreviewCpuResult result;
        result.key = request.key;
        result.request_generation = request.request_generation;
        result.state = AssetPreviewState::ReadyForGpu;
        result.width = request.key.width;
        result.height = request.key.height;
        result.rgba8_pixels.resize(bytes_);
        result.render_payload = std::make_shared<TestMetadata>();
        return result;
    }

    std::atomic<int> calls{0};
    std::atomic<bool> blocked{false};

private:
    std::size_t bytes_;
};

AssetPreviewRequest request_for(
    std::string asset_uuid,
    std::uint64_t artifact_generation = 1) {
    AssetPreviewRequest request;
    request.key.project_uuid = "project-a";
    request.key.asset_uuid = std::move(asset_uuid);
    request.key.artifact_generation = artifact_generation;
    request.key.preview_type = AssetPreviewType::Texture;
    request.key.width = 64;
    request.key.height = 64;
    request.key.preview_settings_generation = 1;
    request.asset_type = nexus::assets::AssetType::Texture;
    request.request_generation = 1;
    request.project_lifecycle_operation_token = 9;
    return request;
}

std::shared_ptr<AssetPreviewRegistry> registry_with(
    const std::shared_ptr<CountingProvider>& provider) {
    auto registry = std::make_shared<AssetPreviewRegistry>();
    assert(registry->register_provider(nexus::assets::AssetType::Texture,
               provider) == AssetPreviewRegistrationResult::Registered);
    return registry;
}

std::vector<AssetPreviewCpuResult> wait_for_gpu(
    AssetPreviewService& service,
    std::size_t expected = 1) {
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    std::vector<AssetPreviewCpuResult> results;
    while (std::chrono::steady_clock::now() < deadline) {
        service.pump_cpu_completions(16);
        auto next = service.take_ready_for_gpu(16);
        results.insert(results.end(),
            std::make_move_iterator(next.begin()),
            std::make_move_iterator(next.end()));
        if (results.size() >= expected) return results;
        std::this_thread::yield();
    }
    return results;
}

void test_csharp_script_never_enters_preview_pipeline() {
    auto provider = std::make_shared<CountingProvider>();
    AssetPreviewService service(registry_with(provider));
    service.activate_project("project-a", 9);
    auto request = request_for("script-asset");
    request.asset_type = nexus::assets::AssetType::CSharpScript;
    request.resolved_input_path = "Assets/Scripts/Player.cs";
    const auto result = service.query_or_schedule(std::move(request));
    assert(result.state == AssetPreviewState::Failed);
    assert(result.error.type == AssetPreviewErrorType::InvalidRequest);
    assert(provider->calls == 0);
    assert(service.stats().queued == 0);
}

void test_request_merging_and_non_blocking_query() {
    auto provider = std::make_shared<CountingProvider>();
    provider->blocked = true;
    AssetPreviewService service(registry_with(provider));
    service.activate_project("project-a", 9);
    const auto request = request_for("texture-1");
    const auto first = service.query_or_schedule(request);
    const auto second = service.query_or_schedule(request);
    assert(first.state == AssetPreviewState::Queued);
    assert(second.state == AssetPreviewState::Queued ||
        second.state == AssetPreviewState::Preparing);
    provider->blocked = false;
    const auto results = wait_for_gpu(service);
    assert(results.size() == 1);
    assert(provider->calls == 1);
    assert(service.stats().merged_requests >= 1);
}

void test_stale_generation_and_reimport_keep_old_handle() {
    auto provider = std::make_shared<CountingProvider>();
    AssetPreviewService service(registry_with(provider));
    service.activate_project("project-a", 9);
    auto request = request_for("texture-2");
    service.query_or_schedule(request);
    auto results = wait_for_gpu(service);
    assert(results.size() == 1);
    assert(service.publish_ready(results[0].key,
        results[0].request_generation, {42, 1}, 32));

    service.invalidate_asset("project-a", "texture-2",
        AssetPreviewInvalidationReason::Reimported);
    const auto stale = service.query_or_schedule(request);
    assert((stale.handle == AssetPreviewHandle{42, 1}));
    assert(stale.showing_stale_preview);

    auto obsolete = results[0];
    assert(!service.publish_ready(obsolete.key,
        obsolete.request_generation, {77, 1}));
    results = wait_for_gpu(service);
    assert(results.size() == 1);
    assert(results[0].request_generation > obsolete.request_generation);
}

void test_move_delete_and_project_isolation() {
    auto provider = std::make_shared<CountingProvider>();
    AssetPreviewService service(registry_with(provider));
    service.activate_project("project-a", 9);
    const auto request = request_for("texture-3");
    service.query_or_schedule(request);
    auto results = wait_for_gpu(service);
    assert(service.publish_ready(results[0].key,
        results[0].request_generation, {3, 1}));

    service.invalidate_asset("project-a", "texture-3",
        AssetPreviewInvalidationReason::Moved);
    assert(service.query_or_schedule(request).state == AssetPreviewState::Ready);
    service.invalidate_asset("project-a", "texture-3",
        AssetPreviewInvalidationReason::Deleted);
    const auto deleted = service.query_or_schedule(request);
    assert(!deleted.handle.valid());
    assert(deleted.state == AssetPreviewState::Cancelled);
    assert(provider->calls == 1);

    auto wrong_project = request;
    wrong_project.key.project_uuid = "project-b";
    assert(service.query_or_schedule(wrong_project).state ==
        AssetPreviewState::Stale);
    service.activate_project("project-b", 10);
    wrong_project.project_lifecycle_operation_token = 10;
    assert(service.query_or_schedule(wrong_project).state ==
        AssetPreviewState::Queued);
}

void test_cancel_close_and_expired_worker_result() {
    auto provider = std::make_shared<CountingProvider>();
    provider->blocked = true;
    AssetPreviewService service(registry_with(provider));
    service.activate_project("project-a", 9);
    service.query_or_schedule(request_for("texture-4"));
    while (provider->calls == 0) std::this_thread::yield();
    service.begin_project_close("project-a");
    provider->blocked = false;
    const auto results = wait_for_gpu(service);
    assert(results.empty());
    assert(service.query_or_schedule(request_for("texture-5")).state ==
        AssetPreviewState::Cancelled);
}

void test_lru_capacity_and_task_summary() {
    auto provider = std::make_shared<CountingProvider>(8);
    AssetPreviewServiceConfig config;
    config.maximum_cache_entries = 2;
    config.maximum_cache_bytes = 32;
    AssetPreviewService service(registry_with(provider), config);
    service.activate_project("project-a", 9);
    for (int index = 0; index < 3; ++index) {
        const auto request = request_for("texture-" + std::to_string(index + 10));
        service.query_or_schedule(request);
        const auto results = wait_for_gpu(service);
        assert(results.size() == 1);
        assert(service.publish_ready(results[0].key,
            results[0].request_generation,
            {static_cast<std::uint64_t>(index + 10), 1}, 4));
    }
    const auto stats = service.stats();
    assert(stats.cache_entries <= 2);
    assert(stats.cache_bytes <= 32);
    assert(stats.evicted_entries >= 1);

    auto blocked = std::make_shared<CountingProvider>();
    blocked->blocked = true;
    AssetPreviewService busy(registry_with(blocked));
    busy.activate_project("project-a", 9);
    busy.query_or_schedule(request_for("texture-task"));
    const auto task = busy.task_view_model();
    assert(task);
    assert(task->task_type == nexus::editor::EditorTaskType::AssetPreview);
    blocked->blocked = false;
}

void test_worker_metadata_is_available_to_inspector_query() {
    auto provider = std::make_shared<CountingProvider>();
    AssetPreviewService service(registry_with(provider));
    service.activate_project("project-a", 9);
    const auto request = request_for("texture-metadata");
    service.query_or_schedule(request);
    const auto results = wait_for_gpu(service);
    assert(results.size() == 1);
    const auto query = service.query_or_schedule(request);
    assert(query.metadata_payload != nullptr);
    assert(std::dynamic_pointer_cast<const TestMetadata>(
        query.metadata_payload) != nullptr);
}

void test_priority_frame_budgets_and_retirement() {
    auto provider = std::make_shared<CountingProvider>(6);
    provider->blocked = true;
    AssetPreviewServiceConfig config;
    config.worker_count = 1;
    config.maximum_upload_bytes_per_frame = 8;
    config.maximum_offscreen_renders_per_frame = 1;
    config.maximum_gpu_image_bytes = 20;
    AssetPreviewService service(registry_with(provider), config);
    service.activate_project("project-a", 9);
    auto warm = request_for("warm");
    warm.priority = AssetPreviewPriority::WarmCache;
    service.query_or_schedule(warm);
    while (provider->calls == 0) std::this_thread::yield();
    auto visible = request_for("visible");
    visible.priority = AssetPreviewPriority::ProjectVisible;
    service.query_or_schedule(visible);
    auto inspector = request_for("inspector");
    inspector.priority = AssetPreviewPriority::Inspector;
    service.query_or_schedule(inspector);
    provider->blocked = false;

    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (provider->calls < 3 && std::chrono::steady_clock::now() < deadline) {
        service.pump_cpu_completions(16);
        std::this_thread::yield();
    }
    service.pump_cpu_completions(16);
    service.begin_frame();
    auto first = service.take_ready_for_gpu(8);
    assert(first.size() == 1);
    // The already-running warm request may finish first, but queued work is
    // promoted so Inspector wins over Project-visible work.
    service.begin_frame();
    auto second = service.take_ready_for_gpu(8);
    assert(second.size() == 1);
    assert(second[0].key.asset_uuid == "inspector" ||
        first[0].key.asset_uuid == "inspector");
    assert(service.publish_ready(second[0].key,
        second[0].request_generation, {100, 1}, 20));

    service.activate_project("project-b", 10);
    const auto retired = service.take_retired_gpu_handles();
    assert(!retired.empty());
    const auto stats = service.stats();
    assert(stats.preview_cache_miss >= 3);
}

} // namespace

void test_material_debounce_and_dependency_cache() {
    auto provider=std::make_shared<CountingProvider>();
    auto registry=std::make_shared<AssetPreviewRegistry>();
    registry->register_provider(nexus::assets::AssetType::Material,provider);
    AssetPreviewServiceConfig config;config.material_debounce=100ms;
    AssetPreviewService service(registry,config);service.activate_project("project-a",9);
    auto first=request_for("material");first.key.preview_type=AssetPreviewType::Material;
    first.asset_type=nexus::assets::AssetType::Material;
    service.query_or_schedule(first);
    auto last=first;last.key.dependency_generation=2;service.query_or_schedule(last);
    assert(!service.wait_for_idle(20ms));assert(provider->calls==0);
    assert(service.wait_for_idle(2s));service.pump_cpu_completions();
    auto ready=service.take_ready_for_gpu(4,AssetPreviewType::Material);
    assert(ready.size()==1 && ready[0].key==last.key && provider->calls==1);
    assert(!service.publish_ready(first.key,1,{99,1}));
    assert(service.publish_ready(last.key,ready[0].request_generation,{100,1}));
    for(int i=0;i<10;++i) assert(service.query_or_schedule(last).state==AssetPreviewState::Ready);
    assert(provider->calls==1);
    last.key.dependency_generation=3;service.query_or_schedule(last);
    assert(service.wait_for_idle(2s));service.begin_frame();service.pump_cpu_completions();
    assert(service.take_ready_for_gpu(4,AssetPreviewType::Material).size()==1 && provider->calls==2);
}

int main() {
    {
        auto provider=std::make_shared<CountingProvider>();
        AssetPreviewService service(registry_with(provider));service.activate_project("project-a",9);
        auto asset=request_for("deleted-path");asset.resolved_input_path="Assets/folder/file.png";
        service.query_or_schedule(asset);auto gpu=wait_for_gpu(service);assert(gpu.size()==1);
        service.invalidate_resolved_path("project-b","Assets/folder",AssetPreviewInvalidationReason::Deleted);
        assert(service.gpu_request_current(asset.key,gpu[0].request_generation));
        service.invalidate_resolved_path("project-a","Assets/folder",AssetPreviewInvalidationReason::Deleted);
        assert(!service.publish_ready(asset.key,gpu[0].request_generation,{200,1},16));
        assert(service.query_or_schedule(asset).state==AssetPreviewState::Cancelled);
    }
    {
        auto provider=std::make_shared<CountingProvider>();provider->blocked=true;
        AssetPreviewService service(registry_with(provider));service.activate_project("project-a",9);
        auto original=request_for("reopened-cpu");service.query_or_schedule(original);
        const auto deadline=std::chrono::steady_clock::now()+2s;
        while(provider->calls==0 && std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
        assert(provider->calls==1);
        service.activate_project("project-a",10);
        auto reopened=original;reopened.project_lifecycle_operation_token=10;
        service.query_or_schedule(reopened);provider->blocked=false;
        assert(service.wait_for_idle(2s));service.pump_cpu_completions(8);
        auto gpu=service.take_ready_for_gpu(8);
        assert(gpu.size()==1 && provider->calls==2 && service.stats().stale_results==1);
    }
    {
        auto provider=std::make_shared<CountingProvider>();provider->blocked=true;
        AssetPreviewService service(registry_with(provider));service.activate_project("project-a",9);
        auto moved=request_for("moved-cpu");service.query_or_schedule(moved);
        const auto deadline=std::chrono::steady_clock::now()+2s;
        while(provider->calls==0 && std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
        assert(provider->calls==1);
        service.invalidate_asset("project-a",moved.key.asset_uuid,AssetPreviewInvalidationReason::Moved);
        moved.resolved_input_path="new-path.png";service.query_or_schedule(moved);provider->blocked=false;
        assert(service.wait_for_idle(2s));service.pump_cpu_completions(8);
        auto gpu=service.take_ready_for_gpu(8);
        assert(gpu.size()==1 && provider->calls==2 && service.stats().stale_results==1);
    }
    {
        auto provider=std::make_shared<CountingProvider>();provider->blocked=true;
        AssetPreviewService service(registry_with(provider));service.activate_project("project-a",9);
        auto blocker=request_for("blocker");service.query_or_schedule(blocker);
        const auto deadline=std::chrono::steady_clock::now()+2s;
        while(provider->calls==0 && std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
        assert(provider->calls==1);
        auto other=request_for("other");other.priority=AssetPreviewPriority::ProjectVisible;service.query_or_schedule(other);
        auto promoted=request_for("promoted");promoted.priority=AssetPreviewPriority::ProjectVisible;service.query_or_schedule(promoted);
        promoted.priority=AssetPreviewPriority::Inspector;service.query_or_schedule(promoted);
        provider->blocked=false;assert(service.wait_for_idle(2s));service.begin_frame();service.pump_cpu_completions(8);
        auto first=service.take_ready_for_gpu(1);assert(first.size()==1 && first[0].key==promoted.key);
        assert(provider->calls==3); // promotion never duplicates preparation
    }
    {
        auto provider=std::make_shared<CountingProvider>();
        AssetPreviewService service(registry_with(provider));
        service.activate_project("project-a",9);
        const auto request=request_for("cell-failure");
        service.query_or_schedule(request);
        auto gpu=wait_for_gpu(service);
        assert(gpu.size()==1);
        service.fail_gpu_request(request.key,gpu[0].request_generation,
            {AssetPreviewErrorType::InternalError,"Preview upload failed.",request.key.asset_uuid,"test GPU failure"});
        for(int i=0;i<200;++i) assert(service.query_or_schedule(request).state==AssetPreviewState::Failed);
        assert(provider->calls==1 && service.stats().queued==0);
        service.invalidate_asset("project-a",request.key.asset_uuid,AssetPreviewInvalidationReason::Modified);
        service.query_or_schedule(request);
        assert(!service.publish_ready(request.key,gpu[0].request_generation,{99,1},16));
        gpu=wait_for_gpu(service); assert(gpu.size()==1 && provider->calls==2);
        assert(service.publish_ready(request.key,gpu[0].request_generation,{100,2},16));
        for(int i=0;i<10;++i) assert(service.query_or_schedule(request).handle.id==100);
        assert(provider->calls==2);
    }
    {
        auto registry = std::make_shared<AssetPreviewRegistry>();
        AssetPreviewService service(registry);
        service.activate_project("project-a",9);
        assert(service.peek_cached(request_for("unrequested").key).state == AssetPreviewState::NotRequested);
        assert(service.stats().cache_entries == 0);
    }
    {
        auto provider=std::make_shared<CountingProvider>();auto registry=std::make_shared<AssetPreviewRegistry>();
        registry->register_provider(nexus::assets::AssetType::Model,provider);
        AssetPreviewService service(registry);service.activate_project("project-a",9);
        auto request=request_for("model");request.key.preview_type=AssetPreviewType::Model;request.asset_type=nexus::assets::AssetType::Model;
        for(int i=0;i<20;++i)service.query_or_schedule(request);
        assert(service.wait_for_idle(2s));service.pump_cpu_completions();
        auto ready=service.take_ready_for_gpu(1,AssetPreviewType::Model);assert(ready.size()==1 && provider->calls==1);
        assert(service.publish_ready(request.key,ready[0].request_generation,{uint64_t{1}<<63,1}));
        for(int i=0;i<20;++i)assert(service.query_or_schedule(request).state==AssetPreviewState::Ready);
        assert(provider->calls==1);
        request.realtime=true;request.model_camera.enabled=true;request.model_camera.yaw_degrees=80;
        service.query_or_schedule(request);service.begin_frame();
        auto rotated=service.take_ready_for_gpu(1,AssetPreviewType::Model);
        assert(rotated.size()==1 && provider->calls==1 && rotated[0].model_camera.yaw_degrees==80);
        const auto obsolete=rotated[0].request_generation;
        request.model_camera.yaw_degrees=100;service.query_or_schedule(request);
        request.model_camera.yaw_degrees=120;service.query_or_schedule(request);
        assert(!service.publish_ready(request.key,obsolete,{123,1}));
        service.begin_frame();rotated=service.take_ready_for_gpu(2,AssetPreviewType::Model);
        assert(rotated.size()==1 && rotated[0].model_camera.yaw_degrees==120 && provider->calls==1);
        assert(service.publish_ready(request.key,rotated[0].request_generation,{(uint64_t{1}<<63)+1,1}));
        for(int i=0;i<20;++i)service.query_or_schedule(request);
        service.begin_frame();assert(service.take_ready_for_gpu(1).empty()); // idle means no redraw
        request.model_camera.distance_scale=.5f;service.query_or_schedule(request);
        service.set_model_preview_visible(request.key,false);service.begin_frame();
        assert(service.take_ready_for_gpu(1).empty());
        service.query_or_schedule(request);rotated=service.take_ready_for_gpu(1);
        assert(rotated.size()==1 && provider->calls==1);
        service.set_model_preview_visible(request.key,false);
        assert(!service.publish_ready(request.key,rotated[0].request_generation,{222,1}));
        service.query_or_schedule(request);service.begin_frame();rotated=service.take_ready_for_gpu(1);
        assert(rotated.size()==1 && provider->calls==1);
        auto imported=request;imported.key.artifact_generation++;imported.key.width=imported.key.height=128;
        service.query_or_schedule(imported);assert(!service.gpu_request_current(request.key,ready[0].request_generation));
        service.invalidate_asset("project-a","model",AssetPreviewInvalidationReason::Deleted);
        assert(service.take_retired_gpu_handles(false).empty());
        assert(!service.take_retired_gpu_handles(true).empty());
    }
    test_material_debounce_and_dependency_cache();
    test_request_merging_and_non_blocking_query();
    test_stale_generation_and_reimport_keep_old_handle();
    test_move_delete_and_project_isolation();
    test_cancel_close_and_expired_worker_result();
    test_lru_capacity_and_task_summary();
    test_worker_metadata_is_available_to_inspector_query();
    test_priority_frame_budgets_and_retirement();
    test_csharp_script_never_enters_preview_pipeline();
    return 0;
}
