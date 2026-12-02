#include "editor/preview/AssetPreviewService.h"
#include "core/ResourceCommitBudget.h"
#include "core/FrameDiagnostics.h"
#include "editor/preview/PreviewStatusText.h"

#include <atomic>
#include <algorithm>
#include <cassert>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <iostream>

namespace {

using namespace sentwin::editor::preview;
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
        {std::lock_guard lock(starts_mutex);starts.push_back(request.key.asset_uuid);}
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
    std::mutex starts_mutex;
    std::vector<std::string> starts;
    void set_bytes(size_t bytes) { bytes_=bytes; }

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
    request.asset_type = sentwin::assets::AssetType::Texture;
    request.request_generation = 1;
    request.project_lifecycle_operation_token = 9;
    return request;
}

std::shared_ptr<AssetPreviewRegistry> registry_with(
    const std::shared_ptr<CountingProvider>& provider) {
    auto registry = std::make_shared<AssetPreviewRegistry>();
    assert(registry->register_provider(sentwin::assets::AssetType::Texture,
               provider) == AssetPreviewRegistrationResult::Registered);
    return registry;
}

void test_commit_budget_and_backpressure(){
    using namespace sentwin::core;
    auto provider=std::make_shared<CountingProvider>();
    AssetPreviewServiceConfig config;config.completion_high_water_count=1;
    AssetPreviewService service(registry_with(provider),config);service.activate_project("project-a",9);
    auto first=request_for("commit-first"),second=request_for("commit-second");
    service.query_or_schedule(first);assert(service.wait_for_idle(2s));
    const auto held=service.stats().retained_cpu_bytes;assert(held>0);
    service.query_or_schedule(second);
    assert(service.stats().commit_backpressured==1);
    ResourceCommitBudget ledger;
    {CommitFrameBinding frame(ledger,1);
        ledger.finish(CommitLane::Texture,CommitReason::TextureUpload,0,3);
        assert(service.pump_cpu_completions()==0);
        assert(service.stats().retained_cpu_bytes==held);
        assert(service.take_ready_for_gpu(1).empty()); // no half-publication
    }
    {CommitFrameBinding frame(ledger,2);assert(service.pump_cpu_completions(1)==1);}
    assert(service.wait_for_idle(2s)); // drain reopens background admission
    assert(provider->calls==2&&service.stats().cpu_completion_count==1);
    auto ready=service.take_ready_for_gpu(1);assert(ready.size()==1);
    {CommitFrameBinding frame(ledger,3);
        ledger.finish(CommitLane::Model,CommitReason::ModelPublish,0,20);
        service.invalidate_asset("project-a",second.key.asset_uuid,AssetPreviewInvalidationReason::Deleted);
        assert(service.pump_cpu_completions()==0&&service.stats().cpu_completion_bytes==0);
        assert(!service.publish_ready(second.key,1,{123,1}));
    }
    service.begin_project_close("project-a");service.shutdown();
    assert(service.stats().retained_cpu_bytes>=ready.front().rgba8_pixels.capacity()); // external lease still charged
    ready.clear();assert(service.stats().retained_cpu_bytes==0);
}

void test_commit_completion_burst(){
    using namespace sentwin::core;
    auto provider=std::make_shared<CountingProvider>();
    AssetPreviewService service(registry_with(provider));service.activate_project("project-a",9);
    for(int i=0;i<40;++i)service.query_or_schedule(request_for("burst-"+std::to_string(i)));
    assert(service.wait_for_idle(2s));assert(provider->calls==40&&service.stats().cpu_completion_count==40&&service.stats().preparing==0);
    ResourceCommitBudget ledger;size_t consumed=0;
    for(uint64_t frame=1;frame<=40&&service.stats().cpu_completion_count;++frame){
        CommitFrameBinding binding(ledger,frame);
        const auto accepted=service.pump_cpu_completions(64);
        assert(accepted>0&&accepted<=32);consumed+=accepted;
        assert(consumed+service.stats().cpu_completion_count==40);
        assert(provider->calls==40&&service.stats().repeated_preparations==0);
    }
    assert(consumed==40&&service.stats().cpu_completion_bytes==0);
    service.begin_project_close("project-a");service.shutdown();assert(service.stats().retained_cpu_bytes==0);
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

void test_material_publications() {
    auto provider=std::make_shared<CountingProvider>();auto registry=std::make_shared<AssetPreviewRegistry>();
    registry->register_provider(sentwin::assets::AssetType::Material,provider);
    AssetPreviewServiceConfig config;config.material_debounce=0ms;
    AssetPreviewService service(registry,config);service.activate_project("project-a",9);
    auto small=request_for("shared");small.asset_type=sentwin::assets::AssetType::Material;small.key.preview_type=AssetPreviewType::Material;
    small.key.content_generation=1;small.dependencies={"texture-a"};auto large=small;large.key.width=large.key.height=512;
    service.query_or_schedule(small);service.query_or_schedule(large);
    auto ready=wait_for_gpu(service,2);assert(ready.size()==2);
    for(const auto& r:ready)assert(service.publish_ready(r.key,r.request_generation,{uint64_t(r.key.width)+100,1}));
    auto next=small;next.key.content_generation=2;const auto pending=service.query_or_schedule(next);
    assert(pending.state!=AssetPreviewState::Ready && pending.showing_stale_preview);
    assert(service.take_retired_gpu_handles().empty()); // ownership transferred, no premature retirement
    assert(service.query_or_schedule(small).state==AssetPreviewState::Stale);
    auto next_large=next;next_large.key.width=next_large.key.height=512;service.query_or_schedule(next_large);
    service.begin_frame();ready=wait_for_gpu(service,2);assert(ready.size()==2);
    for(const auto& r:ready)assert(service.gpu_request_current(r.key,r.request_generation));
    auto current=ready.front();assert(service.publish_ready(current.key,current.request_generation,{777,1}));
    service.invalidate_dependency("project-a","unrelated-texture");
    assert(service.peek_cached(current.key).state==AssetPreviewState::Ready);
    service.invalidate_dependency("project-a","texture-a");
    for(const auto& r:ready)assert(!service.publish_ready(r.key,r.request_generation,{888,1}));
    auto cancelled=next;cancelled.key.content_generation=3;cancelled.key.dependency_generation=4;
    service.query_or_schedule(cancelled);service.begin_frame();ready=wait_for_gpu(service);assert(ready.size()==1);
    service.activate_project("project-a",10);assert(!service.publish_ready(ready[0].key,ready[0].request_generation,{999,1}));
    assert(service.query_or_schedule(cancelled).state==AssetPreviewState::Stale);
    service.shutdown();
}

void test_shared_resource_admission() {
    using namespace sentwin::core;
    ResourceWorkLimits limits;limits.total=limits.cpu=limits.io=1;
    auto gate=std::make_shared<ResourceWorkAdmission>(limits);
    ResourceWorkSpec spec;spec.kind=ResourceWorkKind::TextureDecode;
    auto blocker=gate->request(spec);auto permit=blocker->try_start();
    AssetPreviewServiceConfig config;config.resource_admission=gate;config.demand_grace=30s;
    auto provider=std::make_shared<CountingProvider>();
    AssetPreviewService service(registry_with(provider),config);service.activate_project("project-a",9);
    auto background=request_for("admission-background");background.priority=AssetPreviewPriority::WarmCache;
    service.query_or_schedule(background);
    auto deadline=std::chrono::steady_clock::now()+2s;
    while(gate->statistics().queued!=1&&std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
    assert(gate->statistics().queued==1&&provider->calls==0);
    auto inspector=request_for("admission-inspector");inspector.priority=AssetPreviewPriority::Inspector;inspector.consumer_id=inspector_preview_consumer;
    service.query_or_schedule(inspector);
    deadline=std::chrono::steady_clock::now()+2s;
    while(gate->statistics().queued!=2&&std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
    assert(gate->statistics().queued==2);
    for(int i=0;i<2000;++i)service.query_or_schedule(inspector);
    assert(provider->calls==0&&service.peek_cached(inspector.key).state==AssetPreviewState::Queued);
    permit.finish();blocker.reset();auto gpu=wait_for_gpu(service,2);
    assert(gpu.size()==2&&provider->calls==2&&gate->statistics().outstanding==0);
    {std::lock_guard lock(provider->starts_mutex);assert(provider->starts.front()==inspector.key.asset_uuid);}
    // Cancel at the owner, not at one consumer. Project switch must withdraw
    // every queued old-scope permit without waiting for another resource task.
    blocker=gate->request(spec);permit=blocker->try_start();
    auto old=request_for("old-scope");service.query_or_schedule(old);
    deadline=std::chrono::steady_clock::now()+2s;
    while(gate->statistics().queued!=1&&std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
    assert(gate->statistics().queued==1);service.activate_project("project-b",10);
    assert(gate->statistics().queued==0&&provider->calls==2);
    auto next=request_for("next-scope");next.key.project_uuid="project-b";next.project_lifecycle_operation_token=10;service.query_or_schedule(next);
    deadline=std::chrono::steady_clock::now()+2s;
    while(gate->statistics().queued!=1&&std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
    assert(gate->statistics().queued==1);service.shutdown();
    assert(gate->statistics().queued==0&&provider->calls==2);
}

void test_csharp_script_never_enters_preview_pipeline() {
    auto provider = std::make_shared<CountingProvider>();
    AssetPreviewService service(registry_with(provider));
    service.activate_project("project-a", 9);
    auto request = request_for("script-asset");
    request.asset_type = sentwin::assets::AssetType::CSharpScript;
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
    assert(task->task_type == sentwin::editor::EditorTaskType::AssetPreview);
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
    registry->register_provider(sentwin::assets::AssetType::Material,provider);
    AssetPreviewServiceConfig config;config.material_debounce=100ms;
    AssetPreviewService service(registry,config);service.activate_project("project-a",9);
    auto first=request_for("material");first.key.preview_type=AssetPreviewType::Material;
    first.asset_type=sentwin::assets::AssetType::Material;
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

class OutcomeProvider final:public IAssetPreviewProvider {
public:
    AssetPreviewType preview_type()const noexcept override{return AssetPreviewType::Texture;}
    std::string_view provider_name()const noexcept override{return "Outcome fixture";}
    AssetPreviewCpuResult prepare_cpu(const AssetPreviewRequest& r)override {
        ++calls;AssetPreviewCpuResult out;out.key=r.key;out.request_generation=r.request_generation;
        const auto type=outcome.load();
        if(type==AssetPreviewErrorType::None) {out.state=AssetPreviewState::ReadyForGpu;out.rgba8_pixels.resize(16);return out;}
        out.state=type==AssetPreviewErrorType::Cancelled?AssetPreviewState::Cancelled:
            type==AssetPreviewErrorType::ResourcePending?AssetPreviewState::Waiting:AssetPreviewState::Failed;
        if(omit_reason)return out;
        out.error={type,"fixture reason",r.key.asset_uuid,"untranslated/fixture/path UUID "+r.key.asset_uuid};return out;
    }
    std::atomic<int> calls{0};
    std::atomic<AssetPreviewErrorType> outcome{AssetPreviewErrorType::DecodeFailed};
    std::atomic<bool> omit_reason{false};
};
std::shared_ptr<AssetPreviewRegistry> outcome_registry(const std::shared_ptr<OutcomeProvider>& provider) {
    auto registry=std::make_shared<AssetPreviewRegistry>();registry->register_provider(sentwin::assets::AssetType::Texture,provider);return registry;
}
void test_failure_retry_contracts() {
    for(const auto type:{AssetPreviewErrorType::DecodeFailed,AssetPreviewErrorType::ArtifactMissing,AssetPreviewErrorType::BudgetExceeded,
        AssetPreviewErrorType::TemporaryUnavailable,AssetPreviewErrorType::Cancelled,AssetPreviewErrorType::ResourcePending}) {
        auto provider=std::make_shared<OutcomeProvider>();provider->outcome=type;
        provider->omit_reason=type==AssetPreviewErrorType::Cancelled || type==AssetPreviewErrorType::ResourcePending;
        AssetPreviewService service(outcome_registry(provider));service.activate_project("project-a",9);const auto r=request_for("fixed-failure");
        service.query_or_schedule(r);assert(service.wait_for_idle(2s));service.pump_cpu_completions();
        const auto first=service.query_or_schedule(r);assert(first.error.type==type && first.error.recovery!=AssetPreviewRecovery::None);
        assert(first.state==(type==AssetPreviewErrorType::Cancelled?AssetPreviewState::Cancelled:
            type==AssetPreviewErrorType::ResourcePending?AssetPreviewState::Waiting:AssetPreviewState::Failed));
        for(int i=0;i<5000;++i){service.begin_frame();const auto q=service.query_or_schedule(r);assert(q.state==first.state && q.generation==first.generation);}
        assert(provider->calls==1);
        provider->outcome=AssetPreviewErrorType::None;
        assert(service.retry(r,first.generation));
        for(int i=0;i<100;++i)assert(!service.retry(r,first.generation));
        const auto ready=wait_for_gpu(service);assert(ready.size()==1 && provider->calls==2 && ready[0].request_generation>first.generation);
        service.fail_gpu_request(r.key,first.generation,{AssetPreviewErrorType::DecodeFailed,"late failure",r.key.asset_uuid,"old"});
        assert(!service.publish_ready(r.key,first.generation,{100,1}));
        assert(service.gpu_request_current(r.key,ready[0].request_generation));
        service.wait_gpu_request(r.key,ready[0].request_generation);
        assert(service.query_or_schedule(r).state==AssetPreviewState::Waiting && provider->calls==2);
        assert(service.query_or_schedule(r).error.recovery==AssetPreviewRecovery::ExistingGpuRequest);
        assert(!service.retry(r,ready[0].request_generation)); // healthy in-flight work is not a failed request
        assert(service.publish_ready(r.key,ready[0].request_generation,{101,1}));
        assert(service.query_or_schedule(r).state==AssetPreviewState::Ready && !service.query_or_schedule(r).error.failed());
    }
    {
        auto provider=std::make_shared<OutcomeProvider>();AssetPreviewService service(outcome_registry(provider));service.activate_project("project-a",9);
        auto r=request_for("dependency");r.dependencies={"texture-dependency"};service.query_or_schedule(r);assert(service.wait_for_idle(2s));service.pump_cpu_completions();
        const auto failed=service.query_or_schedule(r);provider->outcome=AssetPreviewErrorType::None;
        service.invalidate_dependency("project-a","texture-dependency");service.query_or_schedule(r);
        auto gpu=wait_for_gpu(service);assert(gpu.size()==1 && gpu[0].request_generation>failed.generation);
        const auto old=gpu[0];auto changed=r;++changed.key.dependency_generation;
        service.query_or_schedule(changed);gpu=wait_for_gpu(service);assert(gpu.size()==1 && provider->calls==3);
        assert(!service.publish_ready(old.key,old.request_generation,{123,1}));
        service.fail_gpu_request(old.key,old.request_generation,{AssetPreviewErrorType::DecodeFailed,"late",r.key.asset_uuid,"old"});
        assert(service.gpu_request_current(changed.key,gpu[0].request_generation));
        assert(service.query_or_schedule(r).state==AssetPreviewState::Stale && !service.retry(r,old.request_generation));
    }
    {
        auto provider=std::make_shared<OutcomeProvider>();AssetPreviewServiceConfig c;c.maximum_failed_entries=1;c.maximum_cache_entries=4;
        auto clock=std::make_shared<std::atomic<int64_t>>(0);c.admission_clock=[clock]{return std::chrono::steady_clock::time_point{}+std::chrono::milliseconds(clock->load());};
        c.failed_eviction_cooldown=100ms;
        AssetPreviewService service(outcome_registry(provider),c);service.activate_project("project-a",9);
        const auto a=request_for("evicted-a"),b=request_for("retained-b");
        for(const auto& r:{a,b}) {service.query_or_schedule(r);assert(service.wait_for_idle(2s));service.pump_cpu_completions();}
        assert(service.stats().failed_record_evictions==1 && service.stats().failed==1 && provider->calls==2);
        for(int i=0;i<5000;++i)assert(service.query_or_schedule(a).error.type==AssetPreviewErrorType::AdmissionSuppressed);
        clock->store(99);assert(service.query_or_schedule(a).state==AssetPreviewState::Waiting && provider->calls==2);
        clock->store(100);service.query_or_schedule(a);assert(service.wait_for_idle(2s));service.pump_cpu_completions();assert(provider->calls==3);
        // Explicit retry of an evicted key bypasses the gate exactly once.
        assert(service.query_or_schedule(b).generation==0);
        assert(service.retry(b,0));assert(!service.retry(b,0));assert(service.wait_for_idle(2s));service.pump_cpu_completions();assert(provider->calls==4);
        auto newer=b;++newer.key.artifact_generation;
        service.query_or_schedule(newer);assert(service.wait_for_idle(2s));service.pump_cpu_completions();assert(provider->calls==5);
        clock->store(1000000);for(int i=0;i<5000;++i)assert(service.query_or_schedule(newer).state==AssetPreviewState::Failed);
        assert(provider->calls==5); // retained deterministic failures never auto-retry, even after cooldown
    }
    {
        auto provider=std::make_shared<CountingProvider>();provider->blocked=true;AssetPreviewServiceConfig c;c.maximum_queued_tasks=1;
        AssetPreviewService service(registry_with(provider),c);service.activate_project("project-a",9);
        service.query_or_schedule(request_for("running"));while(!provider->calls.load())std::this_thread::yield();
        service.query_or_schedule(request_for("queued"));const auto r=request_for("queue-slot");
        const auto waiting=service.query_or_schedule(r);assert(waiting.state==AssetPreviewState::Waiting && !waiting.error.failed());
        for(int i=0;i<1000;++i)assert(service.query_or_schedule(r).generation==waiting.generation);
        assert(provider->calls==1);provider->blocked=false;assert(service.wait_for_idle(2s));service.begin_frame();
        assert(service.wait_for_idle(2s));service.pump_cpu_completions(16);
        assert(provider->calls==3 && service.query_or_schedule(r).generation==waiting.generation);
    }
    {
        auto provider=std::make_shared<CountingProvider>(16);AssetPreviewServiceConfig c;c.maximum_cpu_pixel_bytes=64;
        AssetPreviewService service(registry_with(provider),c);service.activate_project("project-a",9);
        const auto a=request_for("holds-capacity"),b=request_for("wait-capacity");service.query_or_schedule(a);auto first=wait_for_gpu(service);assert(first.size()==1);
        service.query_or_schedule(b);assert(service.wait_for_idle(2s));service.pump_cpu_completions();const auto waiting=service.query_or_schedule(b);
        assert(waiting.state==AssetPreviewState::Waiting && waiting.error.recovery==AssetPreviewRecovery::CapacityThenRetry);
        service.fail_gpu_request(a.key,first[0].request_generation,{AssetPreviewErrorType::TemporaryUnavailable,"release",a.key.asset_uuid,"fixture"});first.clear();
        for(int i=0;i<1000;++i){service.begin_frame();assert(service.query_or_schedule(b).state==AssetPreviewState::Waiting);}
        assert(provider->calls==2);assert(service.retry(b,waiting.generation));auto gpu=wait_for_gpu(service);assert(gpu.size()==1 && provider->calls==3);
    }
    {
        auto provider=std::make_shared<CountingProvider>(65);AssetPreviewServiceConfig low;low.maximum_cpu_pixel_bytes=64;
        AssetPreviewService old_service(registry_with(provider),low);old_service.activate_project("project-a",9);const auto r=request_for("budget-change");
        old_service.query_or_schedule(r);assert(old_service.wait_for_idle(2s));old_service.pump_cpu_completions();assert(old_service.query_or_schedule(r).state==AssetPreviewState::Failed);
        auto high=low;high.maximum_cpu_pixel_bytes=128;AssetPreviewService replacement(registry_with(provider),high);replacement.activate_project("project-a",10);
        auto next=r;next.project_lifecycle_operation_token=10;replacement.query_or_schedule(next);assert(wait_for_gpu(replacement).size()==1);
        assert(old_service.query_or_schedule(r).state==AssetPreviewState::Failed); // budgets are immutable within one session
    }
    {
        namespace lang=sentwin::editor::i18n;const auto locale=lang::locale();AssetPreviewQueryResult q;q.state=AssetPreviewState::Failed;
        q.error=classify_preview_error({AssetPreviewErrorType::ArtifactMissing,"raw UUID/path","uuid","E:/raw/path"});
        lang::set_locale(lang::Locale::English);assert(std::string(preview_status_text(q))=="Preview missing");
        lang::set_locale(lang::Locale::ChineseSimplified);assert(std::string(preview_status_text(q))!="Preview missing");
        assert(q.error.trace_detail=="E:/raw/path" && q.error.asset_uuid=="uuid");lang::set_locale(locale);
    }
}

class CooperativePreviewProvider final : public IAssetPreviewProvider {
public:
    std::atomic<int> calls{0},cancelled{0};
    AssetPreviewType preview_type() const noexcept override{return AssetPreviewType::Model;}
    std::string_view provider_name() const noexcept override{return "Cooperative demand fixture";}
    AssetPreviewCpuResult prepare_cpu(const AssetPreviewRequest& r) override {
        ++calls;
        while(!r.preparation_cancelled->load())std::this_thread::yield();
        ++cancelled;AssetPreviewCpuResult out;out.key=r.key;out.request_generation=r.request_generation;
        out.state=AssetPreviewState::Cancelled;return out;
    }
};

void test_preview_demand_lifecycle() {
    struct Clock {
        std::atomic<int64_t> ticks{0};
        void operator+=(std::chrono::milliseconds delta){ticks.fetch_add(delta.count());}
        auto read() const{return std::chrono::steady_clock::time_point{}+std::chrono::milliseconds(ticks.load());}
    } now;
    AssetPreviewServiceConfig config;
    config.demand_grace=100ms;config.prefetch_keepalive=200ms;config.admission_clock=[&]{return now.read();};
    // Shared full Key: Project scrolling out must not cancel a selected Inspector.
    {
        auto provider=std::make_shared<CooperativePreviewProvider>();auto registry=std::make_shared<AssetPreviewRegistry>();
        registry->register_provider(sentwin::assets::AssetType::Model,provider);
        AssetPreviewService service(registry,config);service.activate_project("project-a",9);
        auto project=request_for("shared-model");project.key.preview_type=AssetPreviewType::Model;project.asset_type=sentwin::assets::AssetType::Model;
        project.consumer_id=project_preview_consumer;project.priority=AssetPreviewPriority::ProjectVisible;
        const auto first=service.query_or_schedule(project);
        const auto deadline=std::chrono::steady_clock::now()+2s;
        while(!provider->calls && std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
        assert(provider->calls==1);
        auto inspector=project;inspector.consumer_id=inspector_preview_consumer;inspector.priority=AssetPreviewPriority::Inspector;
        assert(service.query_or_schedule(inspector).generation==first.generation);
        for(int i=0;i<5000;++i)service.query_or_schedule(inspector);
        assert(service.stats().effective_consumers==2 && service.stats().demand_deadlines==2);
        now+=90ms;service.query_or_schedule(inspector);now+=10ms;service.begin_frame();
        assert(service.stats().effective_consumers==1 && provider->cancelled==0 && provider->calls==1);
        assert(service.stats().cancellations[0]==0);
        // A Scene switch is not a Project/session change.
        service.activate_project("project-a",9);service.query_or_schedule(inspector);
        now+=99ms;service.begin_frame();assert(provider->cancelled==0);
        now+=1ms;service.begin_frame();assert(service.wait_for_idle(2s));
        service.pump_cpu_completions();assert(provider->cancelled==1);
        assert(service.peek_cached(project.key).state==AssetPreviewState::Cancelled);
        const auto stats=service.stats();assert(stats.preparation_reserved_bytes==0 && stats.retained_cpu_bytes==0);
        assert(stats.no_consumer_workers==0 && stats.cancellation_stages[1]==1 && stats.stale_results>=1);
    }
    // Quick scrolling/directory replacement: queued work has a finite grace;
    // renewal within it reuses one identity, then expiry directly removes work.
    {
        auto provider=std::make_shared<CountingProvider>();auto registry=std::make_shared<AssetPreviewRegistry>();
        registry->register_provider(sentwin::assets::AssetType::Material,provider);
        auto cfg=config;cfg.material_debounce=std::chrono::hours(1);cfg.demand_expirations_per_frame=2;
        AssetPreviewService service(registry,cfg);service.activate_project("project-a",9);
        std::vector<AssetPreviewRequest> requests;
        for(int i=0;i<8;++i){auto r=request_for("scroll-"+std::to_string(i));r.consumer_id=project_preview_consumer;
            r.asset_type=sentwin::assets::AssetType::Material;r.key.preview_type=AssetPreviewType::Material;
            service.query_or_schedule(r);requests.push_back(r);}
        const auto generation=service.peek_cached(requests[0].key).generation;
        now+=99ms;assert(service.query_or_schedule(requests[0]).generation==generation);
        now+=1ms;service.begin_frame();assert(service.stats().demand_deadline_visits==2 && service.stats().queued==6);
        service.begin_frame();service.begin_frame();service.begin_frame();assert(service.stats().queued==1);
        now+=99ms;service.begin_frame();assert(service.stats().queued==0 && service.stats().queued_bytes==0 && provider->calls==0);
        const auto visits=service.stats().demand_deadline_visits;
        for(int i=0;i<1000;++i)service.begin_frame();assert(service.stats().demand_deadline_visits==visits);
        // A new visible demand can resume cancellation exactly once, unlike Failed polling.
        const auto resumed=service.query_or_schedule(requests[0]);assert(resumed.generation>generation);
        for(int i=0;i<1000;++i)assert(service.query_or_schedule(requests[0]).generation==resumed.generation);
        assert(service.stats().queued==1 && provider->calls==0);
    }
    // CPU output / GPU budget wait cancellation releases service ownership;
    // an external in-flight owner remains accounted until its completion.
    {
        auto provider=std::make_shared<CountingProvider>();AssetPreviewService service(registry_with(provider),config);
        service.activate_project("project-a",9);auto r=request_for("gpu-wait");r.consumer_id=project_preview_consumer;
        service.query_or_schedule(r);auto results=wait_for_gpu(service);assert(results.size()==1);
        const auto old=results[0].request_generation;service.wait_gpu_request(r.key,old);
        now+=100ms;service.begin_frame();assert(!service.gpu_request_current(r.key,old));
        assert(!service.publish_ready(r.key,old,{777,old}));
        auto stats=service.stats();assert(stats.cancellation_stages[2]==1 && stats.gpu_work_items==1 && stats.no_consumer_gpu_work==1);
        assert(stats.preview_cpu_bytes==0 && stats.retained_cpu_bytes>0 && stats.waiting_bytes==0);
        service.query_or_schedule(r);
        assert(service.stats().no_consumer_gpu_work==1); // New demand cannot claim an old in-flight generation.
        results.clear();service.finish_gpu_request(r.key,old);
        assert(service.stats().gpu_work_items==0);
        service.query_or_schedule(r);results=wait_for_gpu(service);assert(results.size()==1 && provider->calls==2);
        assert(service.stats().repeated_preparations==1);
        const auto diagnostics=service.request_diagnostics();
        const auto row=std::find_if(diagnostics.begin(),diagnostics.end(),[&](const auto& value){return value.key==r.key;});
        assert(row!=diagnostics.end() && row->preparations==2 && row->retries==0 && row->schedule_reason=="DemandReturn" && row->preparation_ms>=0);
        // Delete invalidates CPU results and GPU publication regardless of lease.
        service.invalidate_asset("project-a",r.key.asset_uuid,AssetPreviewInvalidationReason::Deleted);
        assert(!service.publish_ready(r.key,results[0].request_generation,{888,1}));
        const auto deleted_generation=results[0].request_generation;
        results.clear();service.finish_gpu_request(r.key,deleted_generation);
        assert(service.stats().retained_cpu_bytes==0);
    }
    // ReadyForGpu cancellation clears both cache and service queue ownership.
    {
        auto provider=std::make_shared<CountingProvider>();AssetPreviewService service(registry_with(provider),config);
        service.activate_project("project-a",9);auto r=request_for("before-upload");r.consumer_id=inspector_preview_consumer;
        service.query_or_schedule(r);assert(service.wait_for_idle(2s));service.pump_cpu_completions();
        assert(service.stats().retained_cpu_bytes>0);now+=100ms;service.begin_frame();
        assert(service.take_ready_for_gpu(8).empty() && service.stats().retained_cpu_bytes==0);
        // Independent size/settings Keys do not overwrite each other's demand.
        auto other=r;other.key.width=128;auto camera=r;camera.key.preview_settings_generation=2;
        service.query_or_schedule(r);service.query_or_schedule(other);service.query_or_schedule(camera);
        assert(service.stats().demand_keys==3);
        service.begin_project_close("project-a");assert(service.wait_for_idle(2s));service.pump_cpu_completions();
        assert(service.stats().effective_consumers==0 && service.stats().retained_cpu_bytes==0);
        service.activate_project("project-b",10);
        assert(service.query_or_schedule(r).state==AssetPreviewState::Stale);
    }
    {
        auto provider=std::make_shared<CountingProvider>();auto registry=std::make_shared<AssetPreviewRegistry>();
        registry->register_provider(sentwin::assets::AssetType::Material,provider);
        auto cfg=config;cfg.material_debounce=std::chrono::hours(1);cfg.maximum_queued_tasks=1;cfg.maximum_cache_entries=4;
        cfg.maximum_failed_entries=1;cfg.maximum_consumer_leases=2;
        AssetPreviewService service(registry,cfg);service.activate_project("project-a",9);
        auto a=request_for("queue-a");a.asset_type=sentwin::assets::AssetType::Material;a.key.preview_type=AssetPreviewType::Material;
        a.consumer_id=project_preview_consumer;auto b=a;b.key.asset_uuid="queue-b";
        service.query_or_schedule(a);assert(service.query_or_schedule(b).state==AssetPreviewState::Waiting);
        auto c=a;c.key.asset_uuid="lease-capacity";assert(service.query_or_schedule(c).state==AssetPreviewState::Waiting);
        assert(service.stats().demand_deadlines==2 && service.stats().cache_entries==2);
        now+=50ms;service.invalidate_asset("project-a",a.key.asset_uuid,AssetPreviewInvalidationReason::Modified);
        service.begin_frame();assert(service.peek_cached(b.key).state==AssetPreviewState::Queued);
        now+=50ms;service.begin_frame();assert(service.stats().queued==0 && service.stats().effective_consumers==0);
        // Internal queue promotion must not renew demand; cancellation must not
        // poison failure admission when many directory pages are discarded.
        for(int i=0;i<20;++i) {
            auto page=a;page.key.asset_uuid="page-"+std::to_string(i);service.query_or_schedule(page);
            now+=100ms;service.begin_frame();service.pump_cpu_completions();
        }
        assert(provider->calls==0 && service.stats().failed_record_evictions==0 && service.stats().suppressed_admissions==0);
        assert(service.stats().cache_entries<=4);
    }
}

void test_idle_history_accounting() {
    namespace fd=sentwin::core::diagnostics;
    auto provider=std::make_shared<CountingProvider>();
    auto now=std::chrono::steady_clock::now();AssetPreviewServiceConfig config;
    config.admission_clock=[&]{return now;};
    AssetPreviewService service(registry_with(provider),config);service.activate_project("project-a",9);
    for(int i=0;i<128;++i){const auto request=request_for("idle-history-"+std::to_string(i));
        service.query_or_schedule(request);assert(service.wait_for_idle(2s));service.begin_frame();service.pump_cpu_completions(8);
        auto result=service.take_ready_for_gpu(1);assert(result.size()==1);
        assert(service.publish_ready(result[0].key,result[0].request_generation,{uint64_t(i+1),1},16));
        assert(service.debug_validate());}
    const auto before=service.stats();assert(before.ready==128&&before.demand_keys==128);
    for(int i=0;i<2048;++i){fd::Frame frame(true,nullptr);service.begin_frame();const auto a=service.stats();service.stats();
        assert(a.cache_entries==128 && a.ready==128);
        assert(fd::state.counters[size_t(fd::Counter::PreviewStatisticsVisit)]==0 &&
            fd::state.counters[size_t(fd::Counter::PreviewBudgetVisit)]==0);}
    assert(service.debug_validate());
    now+=3s;service.begin_frame();assert(!service.stats().effective_consumers&&!service.stats().demand_keys&&service.debug_validate());
    const auto q=service.query_or_schedule(request_for("idle-history-0"));assert(q.state==AssetPreviewState::Ready&&provider->calls==128);
    assert(service.debug_validate());
    service.invalidate_asset("project-a","idle-history-0",AssetPreviewInvalidationReason::Deleted);
    assert(service.stats().ready==127&&service.debug_validate());
    service.begin_project_close("project-a");assert(service.stats().cache_entries==0&&service.debug_validate());
    std::cout<<"PREVIEW_MAINTENANCE History=128 IdleFrames=2048 StatisticsVisit=0 BudgetVisit=0 DemandExpiry/Reappear/Delete=passed\n";
}

void test_bounded_cache_pressure_cursor() {
    auto provider=std::make_shared<CountingProvider>();AssetPreviewServiceConfig config;config.maximum_cache_entries=128;
    AssetPreviewService service(registry_with(provider),config);service.activate_project("project-a",9);
    std::vector<AssetPreviewCpuResult> pinned;
    for(int i=0;i<128;++i){service.query_or_schedule(request_for("pressure-"+std::to_string(i)));
        assert(service.wait_for_idle(2s));service.begin_frame();service.pump_cpu_completions(8);
        auto result=service.take_ready_for_gpu(1);assert(result.size()==1);
        if(i<96)pinned.push_back(std::move(result[0]));
        else assert(service.publish_ready(result[0].key,result[0].request_generation,{uint64_t(i+1),1},16));}
    const auto before=service.stats().budget_checks;auto request=request_for("after-pinned-prefix");
    assert(service.query_or_schedule(request).state==AssetPreviewState::Waiting);
    assert(service.stats().budget_checks-before==64 && provider->calls==128 && service.debug_validate());
    for(int i=0;i<20;++i)service.query_or_schedule(request);
    assert(service.stats().budget_checks-before==64); // multiple queries cannot refill one frame's work allowance
    service.begin_frame();const auto next=service.query_or_schedule(request);
    assert(next.state==AssetPreviewState::Queued && service.stats().budget_checks-before<=128);
    assert(service.wait_for_idle(2s));assert(provider->calls==129 && service.stats().gpu_work_items==96 && service.debug_validate());
    service.begin_project_close("project-a");assert(service.debug_validate());
}

int main() {
    test_idle_history_accounting();
    test_bounded_cache_pressure_cursor();
    test_preview_demand_lifecycle();
    test_failure_retry_contracts();
    {
        auto provider=std::make_shared<CountingProvider>();AssetPreviewServiceConfig c;c.maximum_queued_request_bytes=1;
        AssetPreviewService service(registry_with(provider),c);service.activate_project("project-a",9);
        const auto r=request_for("descriptor-too-large");
        for(int i=0;i<100;++i)assert(service.query_or_schedule(r).error.type==AssetPreviewErrorType::BudgetExceeded);
        assert(provider->calls==0 && service.stats().queued==0 && service.stats().budget_rejections==1);
    }
    // Real output is charged before pump_cpu_completions, and aliases remain
    // charged across cancellation/project close until the final consumer exits.
    {
        auto provider=std::make_shared<CountingProvider>(16);provider->blocked=true;
        AssetPreviewServiceConfig c;c.worker_count=4;c.maximum_preparation_bytes=32;c.maximum_preparation_bytes_per_request=32;
        c.maximum_cpu_pixel_bytes=64;
        AssetPreviewService service(registry_with(provider),c);service.activate_project("project-a",9);
        for(int i=0;i<4;++i)service.query_or_schedule(request_for("bounded-"+std::to_string(i)));
        while(!provider->calls.load())std::this_thread::yield();
        assert(service.stats().preparation_reserved_bytes==32 && provider->calls==1);
        provider->blocked=false;assert(service.wait_for_idle(2s));
        assert(service.stats().retained_cpu_bytes==40 && service.stats().retained_cpu_bytes<=64);
        service.pump_cpu_completions();auto results=service.take_ready_for_gpu(8);assert(results.size()==1);
        const auto failed=service.query_or_schedule(request_for("bounded-1"));assert(failed.state==AssetPreviewState::Waiting && failed.error.type==AssetPreviewErrorType::CapacityUnavailable);
        auto retained=results[0].render_payload;
        service.begin_project_close("project-a");results.clear();
        assert(service.stats().retained_cpu_bytes==40);retained.reset();assert(service.stats().retained_cpu_bytes==0);
    }
    for(size_t bytes:{8u,9u,65u}) {
        auto provider=std::make_shared<CountingProvider>(bytes);AssetPreviewServiceConfig c;
        c.maximum_upload_bytes_per_frame=8;c.maximum_cpu_pixel_bytes=64;
        AssetPreviewService service(registry_with(provider),c);service.activate_project("project-a",9);
        const auto r=request_for("boundary");service.query_or_schedule(r);assert(service.wait_for_idle(2s));service.pump_cpu_completions();
        if(bytes==8)assert(service.take_ready_for_gpu(1).size()==1);
        else {
            for(int i=0;i<100;++i)assert(service.query_or_schedule(r).error.type==AssetPreviewErrorType::BudgetExceeded);
            assert(provider->calls==1 && service.take_ready_for_gpu(1).empty() && service.stats().retained_cpu_bytes==0);
        }
    }
    {
        auto provider=std::make_shared<CountingProvider>(16);AssetPreviewServiceConfig c;c.maximum_cpu_pixel_bytes=32;c.maximum_cache_bytes=32;
        AssetPreviewService service(registry_with(provider),c);service.activate_project("project-a",9);
        const auto r=request_for("larger-than-cache");service.query_or_schedule(r);assert(service.wait_for_idle(2s));service.pump_cpu_completions();
        for(int i=0;i<100;++i)assert(service.query_or_schedule(r).state==AssetPreviewState::Failed);
        assert(provider->calls==1 && service.stats().budget_rejections==1);
        provider->set_bytes(0);service.query_or_schedule(request_for("cache-pressure"));
        auto result=wait_for_gpu(service);assert(result.size()==1);
        assert(service.publish_ready(result[0].key,result[0].request_generation,{11,1},16)); // evicts positive bytes, not failure
        for(int i=0;i<100;++i)assert(service.query_or_schedule(r).error.type==AssetPreviewErrorType::BudgetExceeded);
        assert(provider->calls==2);
    }
    {
        auto provider=std::make_shared<CountingProvider>(8);provider->blocked=true;
        AssetPreviewService service(registry_with(provider));service.activate_project("project-a",9);
        service.query_or_schedule(request_for("running"));while(!provider->calls.load())std::this_thread::yield();
        auto project=request_for("fair-project");project.priority=AssetPreviewPriority::ProjectVisible;service.query_or_schedule(project);
        for(int i=0;i<16;++i){auto r=request_for("inspector-"+std::to_string(i));r.priority=AssetPreviewPriority::Inspector;service.query_or_schedule(r);}
        provider->blocked=false;assert(service.wait_for_idle(2s));
        const auto position=std::find(provider->starts.begin(),provider->starts.end(),"fair-project")-provider->starts.begin();assert(position<=9);
        service.pump_cpu_completions(64);size_t turn=0,project_turn=99;
        for(int i=0;i<18;++i){service.begin_frame();auto r=service.take_ready_for_gpu(1);assert(r.size()==1);if(r[0].key.asset_uuid=="fair-project")project_turn=turn;++turn;}
        assert(project_turn<=17); // two older lower-class requests share FIFO fairness turns
    }
    test_material_publications();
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
        registry->register_provider(sentwin::assets::AssetType::Model,provider);
        AssetPreviewService service(registry);service.activate_project("project-a",9);
        auto request=request_for("model");request.key.preview_type=AssetPreviewType::Model;request.asset_type=sentwin::assets::AssetType::Model;
        for(int i=0;i<20;++i)service.query_or_schedule(request);
        assert(service.wait_for_idle(2s));service.pump_cpu_completions();
        auto ready=service.take_ready_for_gpu(1,AssetPreviewType::Model);assert(ready.size()==1 && provider->calls==1);
        assert(!service.publish_ready(request.key,ready[0].request_generation,{uint64_t{1}<<63,1}));
        assert(service.peek_cached(request.key).state==AssetPreviewState::Rendering);
        assert(service.publish_ready(request.key,ready[0].request_generation,{uint64_t{1}<<63,1},0,{0,0,0,0,true,false}));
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
        assert(service.publish_ready(request.key,rotated[0].request_generation,{(uint64_t{1}<<63)+1,1},0,{0,0,0,0,true,false}));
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
    test_commit_budget_and_backpressure();
    test_commit_completion_burst();
    test_shared_resource_admission();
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
