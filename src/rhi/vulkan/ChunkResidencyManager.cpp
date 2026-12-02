#include "ChunkResidencyManager.h"
#include "../../core/FrameDiagnostics.h"
#include <numeric>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace sentwin::rhi::vulkan {
namespace {

void set_error(std::string* error, std::string message) {
    if (error) *error = std::move(message);
}

bool protected_from_eviction(const ChunkBudgetDemand& demand) {
    return demand.loading || demand.used_this_frame ||
        demand.selected || demand.initial_coverage_required;
}

} // namespace

void ChunkBudgetWorkingSet::update(size_t index, const ChunkResidencyKey& key,
    const ChunkBudgetDemand& values) {
    namespace fd = sentwin::core::diagnostics;
    fd::count(fd::Counter::BudgetInputVisit);
    if (index != next_input_++) dirty_ = sort_dirty_ = true;
    if (index >= inputs_.size()) {
        inputs_.resize(index + 1);
        dirty_ = sort_dirty_ = true;
    }
    auto& previous = inputs_[index];
    const bool identity_changed = previous.key != key;
    const bool priority_changed = previous.priority != values.priority;
    const bool ordering_changed = previous.bytes != values.bytes ||
        previous.resident != values.resident ||
        protected_from_eviction(previous) != protected_from_eviction(values);
    const bool changed = ordering_changed || identity_changed ||
        previous.requested != values.requested || previous.loading != values.loading ||
        previous.failed != values.failed || previous.used_this_frame != values.used_this_frame ||
        previous.selected != values.selected ||
        previous.initial_coverage_required != values.initial_coverage_required ||
        // Timestamps advance for visible/protected resources, but cannot affect
        // their decision. Always store the latest value for later unprotection.
        (values.resident && !protected_from_eviction(values) &&
            previous.last_used_frame != values.last_used_frame);
    sort_dirty_ |= ordering_changed;
    dirty_ |= changed;
    if (changed || priority_changed) fd::count(fd::Counter::BudgetInputChanged);
    if (!std::isfinite(values.priority) || !std::isfinite(previous.priority)) dirty_ = sort_dirty_ = true;
    // A priority value can advance with loading age without changing an action.
    // Threshold eligibility is still checked, and the cached decision metadata
    // is refreshed in this same traversal (not frozen at the previous priority).
    if (priority_changed && values.requested && !values.resident &&
        !protected_from_eviction(values) &&
        ((previous.priority >= policy_.load_priority_threshold) !=
         (values.priority >= policy_.load_priority_threshold))) dirty_ = true;
    if (valid_ && !identity_changed && index < positions_.size())
        plan_.decisions[positions_[index]].priority = values.priority;
    if (identity_changed) previous.key = key;
    previous.bytes = values.bytes;
    previous.priority = values.priority;
    previous.last_used_frame = values.last_used_frame;
    previous.requested = values.requested;
    previous.resident = values.resident;
    previous.loading = values.loading;
    previous.failed = values.failed;
    previous.used_this_frame = values.used_this_frame;
    previous.selected = values.selected;
    previous.initial_coverage_required = values.initial_coverage_required;
    if (valid_ && !sort_dirty_ && positions_.size() == inputs_.size()) {
        const auto before = [&](size_t l, size_t r) {
            const auto& left = inputs_[l]; const auto& right = inputs_[r];
            if (protected_from_eviction(left) != protected_from_eviction(right))
                return protected_from_eviction(left);
            if (left.priority != right.priority) return left.priority > right.priority;
            if (left.resident != right.resident) return left.resident;
            if (left.bytes != right.bytes) return left.bytes < right.bytes;
            return l < r; // stable_sort starts with the canonical input indices.
        };
        const size_t position = positions_[index];
        // Updates are sequential. Check an adjacent pair only when both new
        // values have arrived; every pair is visited once without another scan,
        // a working-set hash or any pointer escaping the Scene-owned cache.
        if (position && order_[position-1] < index && !before(order_[position-1],index))
            dirty_ = sort_dirty_ = true;
        if (position+1 < order_.size() && order_[position+1] < index && !before(index,order_[position+1]))
            dirty_ = sort_dirty_ = true;
    }
}

void ChunkBudgetWorkingSet::finish_inputs(size_t size) {
    if (next_input_ && next_input_ != size) dirty_ = sort_dirty_ = true;
    if (inputs_.size() != size) {
        inputs_.resize(size);
        dirty_ = sort_dirty_ = true;
    }
}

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
    std::vector<size_t> order;
    uint64_t next_recheck_frame = UINT64_MAX;
    return build_budget_plan(demands, frame, policy, order, true, next_recheck_frame);
}

const ChunkBudgetPlan& ChunkResidencyManager::plan_budget(
    ChunkBudgetWorkingSet& working, uint64_t frame,
    const ChunkBudgetPolicy& policy, bool force_rebuild) const {
    namespace fd = sentwin::core::diagnostics;
    const bool policy_changed = working.policy_.gpu_mesh_budget_bytes != policy.gpu_mesh_budget_bytes ||
        working.policy_.cooldown_frames != policy.cooldown_frames ||
        working.policy_.load_priority_threshold != policy.load_priority_threshold ||
        working.policy_.unload_priority_threshold != policy.unload_priority_threshold;
    const bool time_changed = working.valid_ &&
        (frame < working.evaluated_frame_ || frame >= working.next_recheck_frame_);
    if (policy_changed) fd::count(fd::Counter::BudgetPolicyMiss);
    if (time_changed) fd::count(fd::Counter::BudgetCooldownMiss);
    working.reused_ = working.valid_ && !working.dirty_ && !policy_changed &&
        !time_changed && !force_rebuild;
    if (working.reused_) {
        fd::count(fd::Counter::BudgetPlanReuse);
        working.next_input_ = 0;
        return working.plan_;
    }
    fd::count(fd::Counter::BudgetPlanRebuild);
    working.plan_ = build_budget_plan(working.inputs_, frame, policy, working.order_,
        working.sort_dirty_ || force_rebuild, working.next_recheck_frame_, &working.positions_);
    working.policy_ = policy;
    working.evaluated_frame_ = frame;
    working.dirty_ = working.sort_dirty_ = false;
    working.valid_ = true;
    working.next_input_ = 0;
    return working.plan_;
}

ChunkBudgetPlan ChunkResidencyManager::build_budget_plan(
    const std::vector<ChunkBudgetDemand>& demands, uint64_t frame,
    const ChunkBudgetPolicy& policy, std::vector<size_t>& demand_order,
    bool sort_required, uint64_t& next_recheck_frame, std::vector<size_t>* positions) const {
    namespace fd = sentwin::core::diagnostics;
    next_recheck_frame = UINT64_MAX;
    ChunkBudgetPlan plan;
    plan.statistics.budget_bytes = policy.gpu_mesh_budget_bytes;
    plan.decisions.reserve(demands.size());
    plan.decision_indices.reserve(demands.size());
    if (positions) positions->resize(demands.size());
    if (sort_required) {
    demand_order.resize(demands.size());
    std::iota(demand_order.begin(), demand_order.end(), 0);
    fd::count(fd::Counter::BudgetSortItems, demands.size());
    sentwin::core::diagnostics::Scope sort_profile(sentwin::core::diagnostics::Stage::BudgetSort);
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
    }

    uint64_t selected_bytes = 0;
    for (size_t demand_index : demand_order) {
        if (positions) (*positions)[demand_index] = plan.decisions.size();
        fd::count(fd::Counter::BudgetDecisionVisit);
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
                // Only an otherwise evictable resident can change its decision
                // just by time advancing. Schedule the exact cooldown boundary.
                if (!decision.protected_from_eviction && !cooled) {
                    const uint64_t deadline = policy.cooldown_frames > UINT64_MAX - demand.last_used_frame
                        ? UINT64_MAX : demand.last_used_frame + policy.cooldown_frames;
                    next_recheck_frame = std::min(next_recheck_frame, deadline);
                }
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

} // namespace sentwin::rhi::vulkan
