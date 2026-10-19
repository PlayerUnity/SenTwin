#include "ChunkResidencyManager.h"
#include "../../core/FrameDiagnostics.h"
#include <numeric>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace nexus::rhi::vulkan {
namespace {

void set_error(std::string* error, std::string message) {
    if (error) *error = std::move(message);
}

bool protected_from_eviction(const ChunkBudgetDemand& demand) {
    return demand.loading || demand.used_this_frame ||
        demand.selected || demand.initial_coverage_required;
}

} // namespace

const ChunkBudgetDecision* ChunkBudgetPlan::find(
    const ChunkResidencyKey& key) const {
    const auto found = decision_indices.find(key);
    return found == decision_indices.end() ? nullptr : &decisions[found->second];
}

ChunkResidencyManager::ChunkResidencyManager(
    uint64_t cooldown_frames)
    : cooldown_frames_(cooldown_frames) {}

size_t ChunkResidencyManager::KeyHash::operator()(
    const ChunkResidencyKey& key) const {
    const size_t first = std::hash<std::string>{}(key.mesh_uuid);
    const size_t second = std::hash<uint32_t>{}(key.chunk_index);
    return first ^ (second + 0x9e3779b9u + (first << 6) +
        (first >> 2));
}

bool ChunkResidencyManager::legal_transition(
    ChunkResidencyState from,
    ChunkResidencyState to) {
    if (from == to) return true;
    switch (from) {
    case ChunkResidencyState::Unloaded:
        return to == ChunkResidencyState::QueuedForRead;
    case ChunkResidencyState::QueuedForRead:
        return to == ChunkResidencyState::ReadingArtifact ||
            to == ChunkResidencyState::Unloaded ||
            to == ChunkResidencyState::Failed;
    case ChunkResidencyState::ReadingArtifact:
        return to == ChunkResidencyState::ReadyForUpload ||
            to == ChunkResidencyState::Unloaded ||
            to == ChunkResidencyState::Failed;
    case ChunkResidencyState::ReadyForUpload:
        return to == ChunkResidencyState::Uploading ||
            to == ChunkResidencyState::Unloaded ||
            to == ChunkResidencyState::Failed;
    case ChunkResidencyState::Uploading:
        return to == ChunkResidencyState::Resident ||
            to == ChunkResidencyState::Failed;
    case ChunkResidencyState::Resident:
        return to == ChunkResidencyState::QueuedForEviction;
    case ChunkResidencyState::QueuedForEviction:
        return to == ChunkResidencyState::Unloaded ||
            to == ChunkResidencyState::Resident;
    case ChunkResidencyState::Failed:
        return to == ChunkResidencyState::QueuedForRead ||
            to == ChunkResidencyState::Unloaded;
    }
    return false;
}

bool ChunkResidencyManager::transition(
    ChunkResidencyRecord& record,
    ChunkResidencyState target,
    std::string* error) {
    if (!legal_transition(record.state, target)) {
        set_error(error, "Illegal Chunk residency state transition");
        return false;
    }
    record.state = target;
    return true;
}

ChunkResidencyRecord* ChunkResidencyManager::find_record(
    const ChunkResidencyKey& key,
    std::string* error) {
    const auto found = records_.find(key);
    if (found == records_.end()) {
        set_error(error, "Chunk residency record was not registered");
        return nullptr;
    }
    return &found->second;
}

bool ChunkResidencyManager::register_chunk(
    const ChunkResidencyKey& key,
    ChunkArtifactRange artifact_range,
    std::string* error) {
    std::lock_guard lock(mutex_);
    if (!key.valid() || !artifact_range.valid()) {
        set_error(error, "Chunk identity or Artifact range is invalid");
        return false;
    }
    auto [found, inserted] = records_.try_emplace(key);
    if (!inserted) {
        if (found->second.artifact_range.artifact_path !=
                artifact_range.artifact_path ||
            found->second.artifact_range.offset !=
                artifact_range.offset ||
            found->second.artifact_range.size !=
                artifact_range.size ||
            found->second.artifact_range.checksum !=
                artifact_range.checksum) {
            set_error(error, "Chunk was registered with a different Artifact range");
            return false;
        }
        return true;
    }
    found->second.key = key;
    found->second.artifact_range = std::move(artifact_range);
    return true;
}

bool ChunkResidencyManager::request_load(
    const ChunkResidencyKey& key,
    float priority,
    uint64_t frame,
    std::string* error) {
    std::lock_guard lock(mutex_);
    ChunkResidencyRecord* record = find_record(key, error);
    if (!record || !std::isfinite(priority)) return false;
    record->priority = std::max(record->priority, priority);
    record->last_used_frame = std::max(record->last_used_frame, frame);
    if (record->state == ChunkResidencyState::QueuedForEviction)
        return transition(*record, ChunkResidencyState::Resident, error);
    if (record->state == ChunkResidencyState::Unloaded ||
        record->state == ChunkResidencyState::Failed) {
        record->error.clear();
        return transition(
            *record, ChunkResidencyState::QueuedForRead, error);
    }
    return true;
}

bool ChunkResidencyManager::begin_read(
    const ChunkResidencyKey& key,
    std::string* error) {
    std::lock_guard lock(mutex_);
    auto* record = find_record(key, error);
    return record && transition(
        *record, ChunkResidencyState::ReadingArtifact, error);
}

bool ChunkResidencyManager::complete_read(
    const ChunkResidencyKey& key,
    uint64_t decoded_bytes,
    std::string* error) {
    std::lock_guard lock(mutex_);
    auto* record = find_record(key, error);
    if (!record || decoded_bytes == 0) {
        if (record) set_error(error, "Decoded Chunk payload is empty");
        return false;
    }
    record->resident_bytes = decoded_bytes;
    return transition(
        *record, ChunkResidencyState::ReadyForUpload, error);
}

bool ChunkResidencyManager::begin_upload(
    const ChunkResidencyKey& key,
    std::shared_ptr<GpuUploadTicket> ticket,
    GpuBufferRange gpu_range,
    std::string* error) {
    std::lock_guard lock(mutex_);
    auto* record = find_record(key, error);
    if (!record || !ticket || !gpu_range.valid()) {
        if (record) set_error(error, "Chunk upload ticket or GPU range is invalid");
        return false;
    }
    if (!transition(
            *record, ChunkResidencyState::Uploading, error))
        return false;
    record->upload_ticket = std::move(ticket);
    record->gpu_buffer_range = gpu_range;
    return true;
}

bool ChunkResidencyManager::complete_upload(
    const ChunkResidencyKey& key,
    uint64_t resident_bytes,
    std::string* error) {
    std::lock_guard lock(mutex_);
    auto* record = find_record(key, error);
    if (!record || record->state != ChunkResidencyState::Uploading ||
        !record->upload_ticket || !record->upload_ticket->complete) {
        if (record) set_error(error, "Chunk upload is not complete");
        return false;
    }
    if (record->upload_ticket->failed) {
        record->error = record->upload_ticket->error;
        return transition(
            *record, ChunkResidencyState::Failed, error);
    }
    record->resident_bytes = resident_bytes;
    return transition(
        *record, ChunkResidencyState::Resident, error);
}

bool ChunkResidencyManager::cancel_load(
    const ChunkResidencyKey& key,
    std::string* error) {
    std::lock_guard lock(mutex_);
    auto* record = find_record(key, error);
    if (!record) return false;
    if (record->state == ChunkResidencyState::Uploading ||
        record->state == ChunkResidencyState::Resident ||
        record->state == ChunkResidencyState::QueuedForEviction) {
        set_error(error, "Chunk load cannot be cancelled in its current state");
        return false;
    }
    if (record->state == ChunkResidencyState::Unloaded) return true;
    record->resident_bytes = 0;
    record->upload_ticket.reset();
    record->gpu_buffer_range = {};
    return transition(
        *record, ChunkResidencyState::Unloaded, error);
}

bool ChunkResidencyManager::fail(
    const ChunkResidencyKey& key,
    std::string message,
    std::string* error) {
    std::lock_guard lock(mutex_);
    auto* record = find_record(key, error);
    if (!record || message.empty()) return false;
    if (!transition(*record, ChunkResidencyState::Failed, error))
        return false;
    record->error = std::move(message);
    return true;
}

bool ChunkResidencyManager::retain(
    const ChunkResidencyKey& key,
    uint64_t frame,
    std::string* error) {
    std::lock_guard lock(mutex_);
    auto* record = find_record(key, error);
    if (!record ||
        record->reference_count ==
            std::numeric_limits<uint32_t>::max()) {
        if (record) set_error(error, "Chunk reference count overflow");
        return false;
    }
    ++record->reference_count;
    record->last_used_frame =
        std::max(record->last_used_frame, frame);
    if (record->state == ChunkResidencyState::QueuedForEviction)
        return transition(
            *record, ChunkResidencyState::Resident, error);
    return true;
}

bool ChunkResidencyManager::release(
    const ChunkResidencyKey& key,
    std::string* error) {
    std::lock_guard lock(mutex_);
    auto* record = find_record(key, error);
    if (!record || record->reference_count == 0) {
        if (record) set_error(error, "Chunk reference count is already zero");
        return false;
    }
    --record->reference_count;
    return true;
}

bool ChunkResidencyManager::request_eviction(
    const ChunkResidencyKey& key,
    uint64_t frame,
    std::string* error) {
    std::lock_guard lock(mutex_);
    auto* record = find_record(key, error);
    if (!record) return false;
    if (record->state != ChunkResidencyState::Resident ||
        record->reference_count != 0 ||
        !record->upload_ticket ||
        !record->upload_ticket->complete ||
        record->upload_ticket->failed ||
        frame < record->last_used_frame ||
        frame - record->last_used_frame < cooldown_frames_) {
        set_error(error, "Chunk is not eligible for eviction");
        return false;
    }
    return transition(
        *record, ChunkResidencyState::QueuedForEviction, error);
}

bool ChunkResidencyManager::complete_eviction(
    const ChunkResidencyKey& key,
    std::string* error) {
    std::lock_guard lock(mutex_);
    auto* record = find_record(key, error);
    if (!record || !transition(
            *record, ChunkResidencyState::Unloaded, error))
        return false;
    record->resident_bytes = 0;
    record->upload_ticket.reset();
    record->gpu_buffer_range = {};
    record->priority = 0.0f;
    return true;
}

std::optional<ChunkResidencyRecord> ChunkResidencyManager::find(
    const ChunkResidencyKey& key) const {
    std::lock_guard lock(mutex_);
    const auto found = records_.find(key);
    if (found == records_.end()) return std::nullopt;
    return found->second;
}

ChunkResidencyStatistics ChunkResidencyManager::statistics() const {
    std::scoped_lock lock(mutex_);
    ChunkResidencyStatistics result;
    for (const auto& [key, record] : records_) {
        (void)key;
        switch (record.state) {
        case ChunkResidencyState::Unloaded: ++result.unloaded; break;
        case ChunkResidencyState::QueuedForRead:
            ++result.queued_for_read;
            break;
        case ChunkResidencyState::ReadingArtifact:
            ++result.reading_artifact;
            break;
        case ChunkResidencyState::ReadyForUpload:
            ++result.ready_for_upload;
            break;
        case ChunkResidencyState::Uploading: ++result.uploading; break;
        case ChunkResidencyState::Resident: ++result.resident; break;
        case ChunkResidencyState::QueuedForEviction:
            ++result.queued_for_eviction;
            break;
        case ChunkResidencyState::Failed: ++result.failed; break;
        }
        result.resident_bytes += record.resident_bytes;
        result.reference_count += record.reference_count;
    }
    return result;
}

void ChunkResidencyManager::clear() {
    std::scoped_lock lock(mutex_);
    records_.clear();
}

ChunkBudgetPlan ChunkResidencyManager::plan_budget(
    std::vector<ChunkBudgetDemand> demands,
    uint64_t frame,
    const ChunkBudgetPolicy& policy) const {
    ChunkBudgetPlan plan;
    plan.statistics.budget_bytes = policy.gpu_mesh_budget_bytes;
    plan.decisions.reserve(demands.size());
    plan.decision_indices.reserve(demands.size());
    std::vector<size_t> demand_order(demands.size());
    std::iota(demand_order.begin(), demand_order.end(), 0);
    nexus::core::diagnostics::Scope sort_profile(nexus::core::diagnostics::Stage::BudgetSort);
    std::stable_sort(
        demand_order.begin(), demand_order.end(),
        [&](size_t left_index, size_t right_index) {
            const auto& left = demands[left_index];
            const auto& right = demands[right_index];
            const bool left_protected =
                protected_from_eviction(left);
            const bool right_protected =
                protected_from_eviction(right);
            if (left_protected != right_protected)
                return left_protected;
            if (left.priority != right.priority)
                return left.priority > right.priority;
            if (left.resident != right.resident)
                return left.resident;
            return left.bytes < right.bytes;
        });
    sort_profile.finish();

    uint64_t selected_bytes = 0;
    for (size_t demand_index : demand_order) {
        const ChunkBudgetDemand& demand = demands[demand_index];
        ChunkBudgetDecision decision{
            demand.key,
            ChunkBudgetAction::None,
            demand.bytes,
            demand.priority,
            protected_from_eviction(demand),
        };
        if (demand.failed) {
            ++plan.statistics.failed;
            plan.decision_indices.try_emplace(decision.key, plan.decisions.size());
            plan.decisions.push_back(std::move(decision));
            continue;
        }
        if (demand.requested) ++plan.statistics.requested;

        const bool keep_by_hysteresis =
            demand.resident && demand.requested &&
            demand.priority >= policy.unload_priority_threshold;
        const bool load_by_threshold =
            demand.requested &&
            demand.priority >= policy.load_priority_threshold;
        const bool wants_residency =
            decision.protected_from_eviction ||
            keep_by_hysteresis ||
            (!demand.resident && load_by_threshold) ||
            // A resident Chunk that still belongs to an active demand set
            // should not be discarded merely because it crossed a frustum
            // boundary.  Keep it warm while the mesh budget has room.  This
            // prevents camera motion from turning normal visibility changes
            // into release/reload holes in an otherwise complete model.
            demand.resident;
        const bool fits =
            demand.bytes <=
                policy.gpu_mesh_budget_bytes - std::min(
                    selected_bytes,
                    policy.gpu_mesh_budget_bytes);

        if (wants_residency &&
            (fits || decision.protected_from_eviction)) {
            selected_bytes += demand.bytes;
            if (demand.loading) {
                decision.action = ChunkBudgetAction::KeepResident;
                ++plan.statistics.loading;
            } else if (demand.resident) {
                decision.action = ChunkBudgetAction::KeepResident;
                ++plan.statistics.resident;
            } else {
                decision.action = ChunkBudgetAction::Load;
            }
        } else if (demand.resident) {
            const bool cooled =
                frame >= demand.last_used_frame &&
                frame - demand.last_used_frame >=
                    policy.cooldown_frames;
            if (!decision.protected_from_eviction && cooled) {
                decision.action = ChunkBudgetAction::Evict;
                ++plan.statistics.evicted;
            } else {
                decision.action = ChunkBudgetAction::KeepResident;
                selected_bytes += demand.bytes;
                ++plan.statistics.resident;
            }
        } else if (demand.requested) {
            decision.action = ChunkBudgetAction::BudgetBlocked;
            ++plan.statistics.budget_blocked;
        }
        plan.decision_indices.try_emplace(decision.key, plan.decisions.size());
        plan.decisions.push_back(std::move(decision));
    }
    plan.statistics.selected_bytes = selected_bytes;
    return plan;
}

} // namespace nexus::rhi::vulkan
