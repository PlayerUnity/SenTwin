#include "../../src/rhi/vulkan/ChunkResidencyManager.h"
#include "../../src/core/FrameDiagnostics.h"

#include <iostream>
#include <chrono>
#include <algorithm>
#include <tuple>

using namespace sentwin::rhi::vulkan;

namespace {

bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

ChunkArtifactRange artifact_range(uint64_t offset = 0) {
    return {
        "Library/Artifacts/meshes/test.mesh",
        offset,
        4096,
        16,
        0x12345678u,
    };
}

GpuBufferRange gpu_range(uint64_t generation = 1) {
    return {
        reinterpret_cast<VkBuffer>(static_cast<uintptr_t>(1)),
        256,
        4096,
        16,
        GpuPageId{1},
        generation,
    };
}

std::shared_ptr<GpuUploadTicket> upload_ticket(
    bool complete = false,
    bool failed = false) {
    auto ticket = std::make_shared<GpuUploadTicket>();
    ticket->complete = complete;
    ticket->failed = failed;
    if (failed) ticket->error = "upload failed";
    return ticket;
}

bool reaches_resident(
    ChunkResidencyManager& manager,
    const ChunkResidencyKey& key,
    std::shared_ptr<GpuUploadTicket>& ticket,
    uint64_t frame = 10) {
    std::string error;
    if (!manager.request_load(key, 1.0f, frame, &error) ||
        !manager.begin_read(key, &error) ||
        !manager.complete_read(key, 8192, &error)) {
        std::cerr << error << '\n';
        return false;
    }
    ticket = upload_ticket();
    if (!manager.begin_upload(
            key, ticket, gpu_range(), &error))
        return false;
    ticket->complete = true;
    return manager.complete_upload(key, 4096, &error);
}

bool has_action(
    const ChunkBudgetPlan& plan,
    const ChunkResidencyKey& key,
    ChunkBudgetAction action) {
    const auto* decision = plan.find(key);
    return decision && decision->action == action;
}

} // namespace

int main() {
    bool passed = true;
    std::string error;
    const ChunkResidencyKey key{"mesh", 0};
    ChunkResidencyManager manager(5);
    passed &= require(
        manager.register_chunk(key, artifact_range(), &error),
        "Chunk registration failed");

    passed &= require(
        ChunkResidencyManager::legal_transition(
            ChunkResidencyState::Unloaded,
            ChunkResidencyState::QueuedForRead) &&
        !ChunkResidencyManager::legal_transition(
            ChunkResidencyState::Unloaded,
            ChunkResidencyState::Resident) &&
        !manager.begin_upload(
            key, upload_ticket(), gpu_range(), &error),
        "Illegal Chunk state transition was accepted");

    passed &= require(
        manager.request_load(key, 1.0f, 1, &error) &&
        manager.request_load(key, 2.0f, 2, &error),
        "Repeated Chunk request failed");
    auto record = manager.find(key);
    passed &= require(
        record &&
        record->state == ChunkResidencyState::QueuedForRead &&
        record->priority == 2.0f,
        "Repeated request duplicated or downgraded Chunk state");
    passed &= require(
        manager.cancel_load(key, &error) &&
        manager.find(key)->state ==
            ChunkResidencyState::Unloaded,
        "Queued Chunk load cancellation failed");

    passed &= require(
        manager.request_load(key, 1.0f, 3, &error) &&
        manager.begin_read(key, &error) &&
        manager.cancel_load(key, &error) &&
        manager.find(key)->state ==
            ChunkResidencyState::Unloaded,
        "Reading Chunk cancellation failed");

    passed &= require(
        manager.request_load(key, 1.0f, 4, &error) &&
        manager.begin_read(key, &error) &&
        manager.fail(key, "read failed", &error),
        "Chunk load failure transition failed");
    record = manager.find(key);
    passed &= require(
        record &&
        record->state == ChunkResidencyState::Failed &&
        record->error == "read failed" &&
        manager.request_load(key, 3.0f, 5, &error),
        "Failed Chunk could not be requested again");
    passed &= require(
        manager.cancel_load(key, &error),
        "Retried Chunk could not be cancelled");

    std::shared_ptr<GpuUploadTicket> ticket;
    passed &= require(
        reaches_resident(manager, key, ticket, 10),
        "Valid Chunk state flow did not reach Resident");
    passed &= require(
        manager.retain(key, 10, &error) &&
        !manager.request_eviction(key, 100, &error) &&
        manager.release(key, &error) &&
        !manager.request_eviction(key, 14, &error) &&
        manager.request_eviction(key, 15, &error),
        "Reference or cooldown eviction rule is incorrect");
    passed &= require(
        manager.request_load(key, 5.0f, 16, &error) &&
        manager.find(key)->state ==
            ChunkResidencyState::Resident,
        "Re-request did not cancel queued eviction");
    passed &= require(
        !manager.request_eviction(key, 20, &error),
        "Re-requested Chunk ignored its refreshed cooldown");
    passed &= require(
        manager.request_eviction(key, 21, &error) &&
        manager.complete_eviction(key, &error),
        "Chunk eviction completion failed");
    record = manager.find(key);
    passed &= require(
        record &&
        record->state == ChunkResidencyState::Unloaded &&
        record->resident_bytes == 0 &&
        !record->gpu_buffer_range.valid(),
        "Evicted Chunk retained GPU residency");

    const ChunkResidencyKey uploading_key{"mesh", 1};
    passed &= require(
        manager.register_chunk(
            uploading_key, artifact_range(4096), &error) &&
        manager.request_load(uploading_key, 1.0f, 30, &error) &&
        manager.begin_read(uploading_key, &error) &&
        manager.complete_read(uploading_key, 4096, &error),
        "Uploading test setup failed");
    auto pending_ticket = upload_ticket();
    passed &= require(
        manager.begin_upload(
            uploading_key, pending_ticket,
            gpu_range(2), &error) &&
        !manager.cancel_load(uploading_key, &error) &&
        !manager.request_eviction(uploading_key, 100, &error) &&
        manager.request_load(uploading_key, 5.0f, 100, &error) &&
        manager.find(uploading_key)->state ==
            ChunkResidencyState::Uploading,
        "Uploading Chunk was released or duplicated");
    pending_ticket->complete = true;
    passed &= require(
        manager.complete_upload(
            uploading_key, 4096, &error),
        "Re-requested upload did not complete");

    const ChunkResidencyKey failed_upload_key{"mesh", 2};
    manager.register_chunk(
        failed_upload_key, artifact_range(8192), &error);
    manager.request_load(failed_upload_key, 1.0f, 1, &error);
    manager.begin_read(failed_upload_key, &error);
    manager.complete_read(failed_upload_key, 4096, &error);
    auto failed_ticket = upload_ticket(true, true);
    manager.begin_upload(
        failed_upload_key, failed_ticket,
        gpu_range(3), &error);
    passed &= require(
        manager.complete_upload(
            failed_upload_key, 4096, &error) &&
        manager.find(failed_upload_key)->state ==
            ChunkResidencyState::Failed,
        "Failed upload did not enter Failed state");

    const ChunkBudgetPolicy tight_budget{
        100,
        5,
        10.0f,
        2.0f,
    };
    const ChunkResidencyKey high{"model-a", 0};
    const ChunkResidencyKey medium{"model-a", 1};
    const ChunkResidencyKey low{"model-a", 2};
    auto over_budget = manager.plan_budget({
        {low, 60, 20.0f, 0, true},
        {high, 60, 100.0f, 0, true},
        {medium, 60, 50.0f, 0, true},
    }, 10, tight_budget);
    passed &= require(
        has_action(over_budget, high, ChunkBudgetAction::Load) &&
        has_action(
            over_budget, medium,
            ChunkBudgetAction::BudgetBlocked) &&
        has_action(
            over_budget, low,
            ChunkBudgetAction::BudgetBlocked) &&
        over_budget.statistics.requested == 3 &&
        over_budget.statistics.budget_blocked == 2,
        "Over-budget planning did not prefer the highest Priority Chunk");

    auto camera_edge = manager.plan_budget({
        {high, 60, 5.0f, 10, true, true},
    }, 12, tight_budget);
    passed &= require(
        has_action(
            camera_edge, high,
            ChunkBudgetAction::KeepResident),
        "Load/unload hysteresis did not retain a resident edge Chunk");
    auto camera_return = manager.plan_budget({
        {high, 60, -1.0f, 10, false, true},
    }, 14, tight_budget);
    passed &= require(
        has_action(
            camera_return, high,
            ChunkBudgetAction::KeepResident),
        "Camera movement evicted a Chunk before cooldown");
    auto camera_away = manager.plan_budget({
        {high, 60, -1.0f, 10, false, true},
    }, 15, tight_budget);
    passed &= require(
        has_action(
            camera_away, high,
            ChunkBudgetAction::KeepResident),
        "A resident Chunk was evicted despite fitting the GPU budget");
    auto camera_reloaded = manager.plan_budget({
        {high, 60, 100.0f, 16, true},
    }, 16, tight_budget);
    passed &= require(
        has_action(
            camera_reloaded, high,
            ChunkBudgetAction::Load),
        "Returning camera could not reload an evicted Chunk");

    const ChunkResidencyKey scene_a{"scene-a", 0};
    const ChunkResidencyKey scene_b{"scene-b", 0};
    auto scene_switch = manager.plan_budget({
        {scene_a, 60, -1.0f, 1, false, true},
        {scene_b, 60, 80.0f, 20, true},
    }, 20, tight_budget);
    passed &= require(
        has_action(
            scene_switch, scene_a,
            ChunkBudgetAction::Evict) &&
        has_action(
            scene_switch, scene_b,
            ChunkBudgetAction::Load),
        "Scene switch did not replace cold residency with new demand");

    ChunkBudgetPolicy roomy_budget = tight_budget;
    roomy_budget.gpu_mesh_budget_bytes = 180;
    auto stable_active_model = manager.plan_budget({
        {scene_a, 60, -1.0f, 1, false, true},
        {scene_b, 60, 80.0f, 20, true, true},
    }, 100, roomy_budget);
    passed &= require(
        has_action(
            stable_active_model, scene_a,
            ChunkBudgetAction::KeepResident) &&
        has_action(
            stable_active_model, scene_b,
            ChunkBudgetAction::KeepResident) &&
        stable_active_model.statistics.evicted == 0,
        "Active-model Chunk residency was not stable within budget");

    const ChunkResidencyKey model_a{"model-a", 3};
    const ChunkResidencyKey model_b{"model-b", 0};
    auto competing_models = manager.plan_budget({
        {model_a, 70, 40.0f, 20, true},
        {model_b, 70, 90.0f, 20, true},
    }, 20, tight_budget);
    passed &= require(
        has_action(
            competing_models, model_b,
            ChunkBudgetAction::Load) &&
        has_action(
            competing_models, model_a,
            ChunkBudgetAction::BudgetBlocked),
        "Multiple models did not compete by Priority");

    const ChunkResidencyKey selected{"selected", 0};
    const ChunkResidencyKey uploading{"uploading", 0};
    const ChunkResidencyKey initial{"initial", 0};
    const ChunkResidencyKey pending_initial{"pending-initial", 0};
    auto protected_plan = manager.plan_budget({
        {selected, 80, -10.0f, 0, false, true, false,
            false, false, true, false},
        {uploading, 80, -10.0f, 0, false, false, true},
        {initial, 80, -10.0f, 0, false, true, false,
            false, false, false, true},
        {pending_initial, 80, 100000.0f, 0, false, false,
            false, false, false, false, true},
    }, 100, tight_budget);
    passed &= require(
        has_action(
            protected_plan, selected,
            ChunkBudgetAction::KeepResident) &&
        has_action(
            protected_plan, uploading,
            ChunkBudgetAction::KeepResident) &&
        has_action(
            protected_plan, initial,
            ChunkBudgetAction::KeepResident) &&
        has_action(
            protected_plan, pending_initial,
            ChunkBudgetAction::Load) &&
        protected_plan.statistics.evicted == 0,
        "Protected or pending InitialCoverage Chunk was not retained");

    const ChunkResidencyKey reload{"reload", 0};
    auto failed_plan = manager.plan_budget({
        {reload, 50, 100.0f, 0, true, false, false, true},
    }, 1, tight_budget);
    auto reload_plan = manager.plan_budget({
        {reload, 50, 100.0f, 2, true},
    }, 2, tight_budget);
    passed &= require(
        failed_plan.statistics.failed == 1 &&
        has_action(
            reload_plan, reload,
            ChunkBudgetAction::Load),
        "Failed Chunk could not participate in a later reload");

    ChunkResidencyManager lifecycle;
    const ChunkResidencyKey lifecycle_key{"lifecycle", 0};
    passed &= require(
        lifecycle.register_chunk(
            lifecycle_key, artifact_range()) &&
        lifecycle.statistics().unloaded == 1,
        "Visibility lifecycle test could not register a Chunk");
    lifecycle.clear();
    const auto cleared = lifecycle.statistics();
    passed &= require(
        cleared.unloaded == 0 &&
        cleared.resident == 0 &&
        cleared.reference_count == 0,
        "Visibility shutdown did not clear Chunk Residency state");

    std::vector<ChunkBudgetDemand> industrial_demands;
    for (uint32_t index = 0; index < 7193; ++index) {
        industrial_demands.push_back({
            {"industrial-mesh-" + std::to_string(index), 0},
            3672, 100000.0f, 0, true, false, false, false,
            false, false, true});
    }
    const auto lookup_started = std::chrono::steady_clock::now();
    const auto industrial_plan = manager.plan_budget(industrial_demands, 1);
    auto copied_plan = industrial_plan;
    auto moved_plan = std::move(copied_plan);
    for (const auto& demand : industrial_demands) {
        passed &= require(
            has_action(industrial_plan, demand.key, ChunkBudgetAction::Load) &&
            has_action(moved_plan, demand.key, ChunkBudgetAction::Load),
            "Industrial plan lookup or move/copy lost a required Chunk");
    }
    passed &= require(!industrial_plan.find({"missing", 0}),
        "Missing budget key resolved to another Chunk");
    std::cout << "7193 Chunk plan build and indexed lookups: "
        << std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - lookup_started).count() << " ms\n";

    ChunkRestoreFrameBudget restore;
    for (size_t index = 0; index < 256; ++index)
        passed &= require(restore.try_admit(3672, 0.5),
            "Small cached Chunks still throttled to eight per frame");
    passed &= require(!restore.try_admit(3672, 0.5), "Chunk count budget exceeded");
    ChunkRestoreFrameBudget time_budget;
    passed &= require(time_budget.try_admit(1, 0.0) &&
        !time_budget.try_admit(1, 2.0), "Restore CPU time budget exceeded");
    ChunkRestoreFrameBudget byte_budget;
    passed &= require(byte_budget.try_admit(byte_budget.maximum_bytes, 0.0) &&
        !byte_budget.try_admit(1, 0.0), "Restore byte budget exceeded");
    ChunkRestoreFrameBudget oversized;
    passed &= require(oversized.try_admit(oversized.maximum_bytes + 1, 0.0) &&
        !oversized.try_admit(1, 0.0), "Oversized Chunk starved or escaped budget");
    size_t remaining = 7193;
    size_t restore_frames = 0;
    while (remaining != 0) {
        ChunkRestoreFrameBudget frame_budget;
        while (remaining != 0 && frame_budget.try_admit(3672, 0.5)) --remaining;
        ++restore_frames;
    }
    passed &= require(restore_frames == 29,
        "Small Chunk restore still requires about 900 admission frames");
    std::cout << "7193 small Chunk admissions (synthetic CPU time): "
        << restore_frames << " frames\n";
    passed &= require(!chunk_residency_update_required(true, true),
        "Validated unchanged resident chunk repeated restoration");
    passed &= require(chunk_residency_update_required(true, false) &&
        chunk_residency_update_required(false, true) &&
        chunk_residency_update_required(false, false),
        "Residency reuse suppressed eviction, upload/failure retry or cleanup");
    {
        std::vector<ChunkBudgetDemand> inputs;
        for (uint32_t i = 0; i < 1000; ++i) {
            ChunkBudgetDemand demand;
            demand.key = {"stable-order-test", i};
            demand.bytes = (i % 7 + 1) * 1024;
            demand.priority = static_cast<float>(i % 11);
            demand.requested = true;
            demand.resident = i % 3 == 0;
            demand.loading = i % 23 == 0;
            demand.used_this_frame = i % 17 == 0;
            demand.selected = i % 31 == 0;
            demand.initial_coverage_required = i % 41 == 0;
            inputs.push_back(std::move(demand));
        }
        auto expected = inputs;
        const auto protect = [](const ChunkBudgetDemand& d) {
            return d.loading || d.used_this_frame || d.selected || d.initial_coverage_required;
        };
        std::stable_sort(expected.begin(), expected.end(), [&](const auto& left, const auto& right) {
            if (protect(left) != protect(right)) return protect(left);
            if (left.priority != right.priority) return left.priority > right.priority;
            if (left.resident != right.resident) return left.resident;
            return left.bytes < right.bytes;
        });
        ChunkResidencyManager ordering_manager;
        const auto ordered = ordering_manager.plan_budget(std::move(inputs), 1000, {});
        passed &= require(ordered.decisions.size() == expected.size(), "Budget sort dropped demands");
        for (size_t i = 0; i < expected.size(); ++i)
            passed &= require(ordered.decisions[i].key == expected[i].key &&
                ordered.find(expected[i].key) == &ordered.decisions[i],
                "Index sort changed legacy stable order or decision lookup identity");
    }
    {
        namespace fd = sentwin::core::diagnostics;
        ChunkBudgetWorkingSet working;
        ChunkBudgetPolicy policy;
        policy.gpu_mesh_budget_bytes = 100;
        policy.cooldown_frames = 5;
        ChunkBudgetDemand d{{"cooldown",0},80,2.f,10,false,true};
        const auto update = [&] { working.update(0,d.key,d); working.finish_inputs(1); };
        update();
        policy.gpu_mesh_budget_bytes = 0;
        passed &= require(manager.plan_budget(working,11,policy).find(d.key)->action == ChunkBudgetAction::KeepResident,
            "Young unprotected resident was prematurely evicted");
        update(); manager.plan_budget(working,14,policy);
        passed &= require(working.reused(), "Unchanged cooldown window was not reused");
        update();
        passed &= require(manager.plan_budget(working,15,policy).find(d.key)->action == ChunkBudgetAction::Evict && !working.reused(),
            "Cached budget froze cooldown expiry");
        update();
        passed &= require(manager.plan_budget(working,12,policy).find(d.key)->action == ChunkBudgetAction::KeepResident,
            "Frame rollback retained a future eviction");
        // Failure recovery and a larger actual policy budget must unblock a load.
        d.resident = false; d.requested = true; d.failed = true; update();
        passed &= require(manager.plan_budget(working,16,policy).statistics.failed == 1, "Failed state was cached away");
        d.failed = false; update();
        passed &= require(manager.plan_budget(working,17,policy).find(d.key)->action == ChunkBudgetAction::BudgetBlocked,
            "Budget shortage no longer blocks loads");
        policy.gpu_mesh_budget_bytes = 100;
        update();
        passed &= require(manager.plan_budget(working,18,policy).find(d.key)->action == ChunkBudgetAction::Load,
            "Budget recovery left a waiting resource permanently blocked");
        d.resident = d.requested = d.used_this_frame = true;
        update(); manager.plan_budget(working,19,policy);
        fd::state.active = true; fd::state.counters.fill(0);
        for (uint64_t frame = 20; frame < 120; ++frame) {
            d.last_used_frame = frame; update(); manager.plan_budget(working,frame,policy);
            passed &= require(working.reused(), "Visible resident timestamp invalidated a stable decision");
        }
        const auto count = [](fd::Counter c) { return fd::state.counters[static_cast<size_t>(c)]; };
        passed &= require(count(fd::Counter::BudgetPlanReuse)==100 && count(fd::Counter::BudgetSortItems)==0 &&
            count(fd::Counter::BudgetDecisionVisit)==0 && count(fd::Counter::BudgetInputChanged)==0,
            "Stable budget still sorted, rebuilt decisions or invalidated advancing protected timestamps");
        fd::state.active = false;
        working.finish_inputs(0);
        passed &= require(manager.plan_budget(working,121,policy).decisions.empty(), "Deletion retained budget input");
        update();
        passed &= require(manager.plan_budget(working,122,policy).find(d.key), "Undo-like restoration lost budget input");
        d.key.mesh_uuid = "reimport-generation-2"; update();
        const auto& replaced = manager.plan_budget(working,123,policy);
        passed &= require(replaced.find(d.key) && !replaced.find({"cooldown",0}), "Replacement retained old resource identity");
    }
    {
        // Compare every decision and statistic against the uncached planner over
        // changing state, priority/age, protection, policy, member order and time.
        ChunkBudgetWorkingSet cache;
        ChunkBudgetPolicy policy; policy.cooldown_frames=7; policy.gpu_mesh_budget_bytes=240;
        std::vector<ChunkBudgetDemand> inputs;
        for (uint32_t i=0;i<31;++i) inputs.push_back({{"cache-oracle",i},20+i,float(i%9),0,true,i%2==0});
        for (uint64_t iteration=1;iteration<=300;++iteration) {
            auto& d=inputs[iteration%inputs.size()];
            switch (iteration%11) {
            case 0: d.priority+=1.f; break; // Loading age / priority progression.
            case 1: d.bytes+=3; break;
            case 2: d.resident=!d.resident; break;
            case 3: d.loading=!d.loading; break;
            case 4: d.failed=!d.failed; break;
            case 5: d.used_this_frame=!d.used_this_frame; break;
            case 6: d.selected=!d.selected; break;
            case 7: d.initial_coverage_required=!d.initial_coverage_required; break;
            case 8: d.requested=!d.requested; break;
            case 9: d.last_used_frame=iteration; break;
            default: std::reverse(inputs.begin(),inputs.end()); break;
            }
            if (iteration%17==0) policy.gpu_mesh_budget_bytes=(iteration%5)*120;
            if (iteration%23==0) policy.load_priority_threshold=float(iteration%8);
            if (iteration%29==0) policy.unload_priority_threshold=float(iteration%4);
            if (iteration%31==0) policy.cooldown_frames=iteration%13;
            for (size_t i=0;i<inputs.size();++i) cache.update(i,inputs[i].key,inputs[i]);
            cache.finish_inputs(inputs.size());
            const uint64_t frame=iteration%71==0?1:iteration;
            const auto expected=manager.plan_budget(inputs,frame,policy);
            const auto& actual=manager.plan_budget(cache,frame,policy);
            const auto& a=actual.statistics; const auto& e=expected.statistics;
            passed &= require(std::tie(a.requested,a.loading,a.resident,a.evicted,a.budget_blocked,a.failed,a.selected_bytes,a.budget_bytes)==
                std::tie(e.requested,e.loading,e.resident,e.evicted,e.budget_blocked,e.failed,e.selected_bytes,e.budget_bytes) &&
                actual.decisions.size()==expected.decisions.size(), "Cached budget statistics differ from uncached planner");
            for (size_t i=0;i<expected.decisions.size();++i) {
                const auto& x=actual.decisions[i]; const auto& y=expected.decisions[i];
                passed &= require(x.key==y.key && x.action==y.action && x.bytes==y.bytes &&
                    x.priority==y.priority && x.protected_from_eviction==y.protected_from_eviction,
                    "Cached budget changed decision order, protection or action");
            }
        }
    }
    {
        namespace fd = sentwin::core::diagnostics;
        ChunkBudgetWorkingSet cache;
        std::vector<ChunkBudgetDemand> inputs;
        for (uint32_t i=0;i<32;++i)
            inputs.push_back({{"age-priority",i},20,float(i%7),0,true,true,false,false,true});
        for (size_t i=0;i<inputs.size();++i) cache.update(i,inputs[i].key,inputs[i]);
        cache.finish_inputs(inputs.size()); manager.plan_budget(cache,1);
        fd::state.active=true; fd::state.counters.fill(0);
        for (uint64_t frame=2;frame<102;++frame) {
            for (size_t i=0;i<inputs.size();++i) {
                inputs[i].priority+=2; inputs[i].last_used_frame=frame;
                cache.update(i,inputs[i].key,inputs[i]);
            }
            cache.finish_inputs(inputs.size());
            const auto& plan=manager.plan_budget(cache,frame);
            passed &= require(cache.reused(), "Loading age unnecessarily invalidated a still ordered/eligible plan");
            for (const auto& d:inputs)
                passed &= require(plan.find(d.key)->priority==d.priority, "Priority metadata froze during cache reuse");
        }
        passed &= require(fd::state.counters[static_cast<size_t>(fd::Counter::BudgetSortItems)]==0 &&
            fd::state.counters[static_cast<size_t>(fd::Counter::BudgetDecisionVisit)]==0,
            "Loading-age reuse still sorted or rebuilt decisions");
        fd::state.active=false;
        // A changed ordering/tie, crossing a load threshold, or a partially
        // updated input sequence must conservatively return to the planner.
        inputs[0].priority+=100;
        cache.update(0,inputs[0].key,inputs[0]); cache.finish_inputs(inputs.size());
        const auto& partial=manager.plan_budget(cache,102);
        passed &= require(!cache.reused() && partial.decisions.front().key==inputs[0].key,
            "Partial updates reused unchecked ordering");
    }
    {
        ChunkBudgetWorkingSet cache;
        ChunkBudgetPolicy policy; policy.gpu_mesh_budget_bytes=80; policy.cooldown_frames=0;
        std::vector<ChunkBudgetDemand> inputs{
            {{"older-resident",0},80,10.f,0,true,true},
            {{"waiting",0},80,1.f,0,true,false}};
        const auto update=[&] {
            for (size_t i=0;i<inputs.size();++i) cache.update(i,inputs[i].key,inputs[i]);
            cache.finish_inputs(inputs.size());
        };
        update();
        passed &= require(manager.plan_budget(cache,100,policy).find(inputs[1].key)->action==ChunkBudgetAction::BudgetBlocked,
            "Waiting-resource fixture did not exhaust budget");
        inputs[1].priority=11.f; update();
        const auto& progressed=manager.plan_budget(cache,101,policy);
        passed &= require(!cache.reused() && progressed.find(inputs[1].key)->action==ChunkBudgetAction::Load &&
            progressed.find(inputs[0].key)->action==ChunkBudgetAction::Evict,
            "Loading-age priority could not displace a cooled lower-priority resource");
        inputs.resize(1); inputs[0]={{"threshold",0},80,0.f,0,true,false}; update();
        passed &= require(manager.plan_budget(cache,102,policy).find(inputs[0].key)->action==ChunkBudgetAction::BudgetBlocked,
            "Below-threshold load was admitted");
        inputs[0].priority=2.f; update();
        passed &= require(manager.plan_budget(cache,103,policy).find(inputs[0].key)->action==ChunkBudgetAction::Load && !cache.reused(),
            "Load eligibility crossing was frozen despite unchanged single-item order");
    }
    return passed ? 0 : 1;
}
