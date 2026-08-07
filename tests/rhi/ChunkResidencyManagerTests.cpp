#include "../../src/rhi/vulkan/ChunkResidencyManager.h"

#include <iostream>

using namespace nexus::rhi::vulkan;

namespace {

bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

ChunkArtifactRange artifact_range(uint64_t offset = 0) {
    return {
        "Library/Artifacts/meshes/test.nmesh",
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

    return passed ? 0 : 1;
}
