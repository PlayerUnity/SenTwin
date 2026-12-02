#pragma once

#include "GpuPageAllocator.h"
#include "GpuUploadQueue.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace sentwin::rhi::vulkan {

enum class ChunkResidencyState : uint8_t {
    Unloaded,
    QueuedForRead,
    ReadingArtifact,
    ReadyForUpload,
    Uploading,
    Resident,
    QueuedForEviction,
    Failed,
};

struct ChunkResidencyKey {
    std::string mesh_uuid;
    uint32_t chunk_index = 0;

    bool valid() const { return !mesh_uuid.empty(); }
    auto operator<=>(const ChunkResidencyKey&) const = default;
};

struct ChunkArtifactRange {
    std::filesystem::path artifact_path;
    uint64_t offset = 0;
    uint64_t size = 0;
    uint32_t alignment = 1;
    uint32_t checksum = 0;

    bool valid() const {
        return !artifact_path.empty() && size > 0 &&
            alignment > 0 &&
            (alignment & (alignment - 1)) == 0 &&
            offset % alignment == 0;
    }
};

struct ChunkResidencyRecord {
    ChunkResidencyKey key;
    ChunkResidencyState state = ChunkResidencyState::Unloaded;
    uint64_t last_used_frame = 0;
    uint32_t reference_count = 0;
    uint64_t resident_bytes = 0;
    float priority = 0.0f;
    std::shared_ptr<GpuUploadTicket> upload_ticket;
    ChunkArtifactRange artifact_range;
    GpuBufferRange gpu_buffer_range;
    std::string error;
};

enum class ChunkBudgetAction : uint8_t {
    None,
    Load,
    KeepResident,
    Evict,
    BudgetBlocked,
};

struct ChunkBudgetDemand {
    ChunkResidencyKey key;
    uint64_t bytes = 0;
    float priority = 0.0f;
    uint64_t last_used_frame = 0;
    bool requested = false;
    bool resident = false;
    bool loading = false;
    bool failed = false;
    bool used_this_frame = false;
    bool selected = false;
    bool initial_coverage_required = false;
};

struct ChunkBudgetDecision {
    ChunkResidencyKey key;
    ChunkBudgetAction action = ChunkBudgetAction::None;
    uint64_t bytes = 0;
    float priority = 0.0f;
    bool protected_from_eviction = false;
};

struct ChunkBudgetStatistics {
    uint64_t requested = 0;
    uint64_t loading = 0;
    uint64_t resident = 0;
    uint64_t evicted = 0;
    uint64_t budget_blocked = 0;
    uint64_t failed = 0;
    uint64_t selected_bytes = 0;
    uint64_t budget_bytes = 0;
};

struct ChunkBudgetPolicy {
    uint64_t gpu_mesh_budget_bytes =
        512ull * 1024ull * 1024ull;
    uint64_t cooldown_frames = 300;
    float load_priority_threshold = 1.0f;
    float unload_priority_threshold = 0.0f;
};

struct ChunkBudgetPlan {
    std::vector<ChunkBudgetDecision> decisions;
    ChunkBudgetStatistics statistics;

    // Store indices, not pointers: returned plans remain valid after move/copy.
    struct KeyHash {
        size_t operator()(const ChunkResidencyKey& key) const {
            const auto first = std::hash<std::string>{}(key.mesh_uuid);
            const auto second = std::hash<uint32_t>{}(key.chunk_index);
            return first ^ (second + 0x9e3779b9u + (first << 6) + (first >> 2));
        }
    };
    std::unordered_map<ChunkResidencyKey, size_t, KeyHash> decision_indices;

    const ChunkBudgetDecision* find(
        const ChunkResidencyKey& key) const;
};

// Scene-scoped value cache, owned by the existing Demand working set. No GPU
// ownership or cached Range validity. Inputs are updated during fresh residency
// checks, rather than hashed in a second traversal.
class ChunkBudgetWorkingSet {
public:
    void update(size_t index, const ChunkResidencyKey& key, const ChunkBudgetDemand& values);
    void finish_inputs(size_t size);
    bool reused() const { return reused_; }
private:
    friend class ChunkResidencyManager;
    std::vector<ChunkBudgetDemand> inputs_;
    std::vector<size_t> order_;
    std::vector<size_t> positions_; // input index -> sorted decision position
    ChunkBudgetPlan plan_;
    ChunkBudgetPolicy policy_;
    bool dirty_ = true, sort_dirty_ = true, valid_ = false, reused_ = false;
    uint64_t evaluated_frame_ = 0, next_recheck_frame_ = UINT64_MAX;
    size_t next_input_ = 0;
};

// CPU allocation/enqueue budget. Actual transfer bytes are still bounded by
// GpuUploadQueue; a single oversized chunk is admitted to guarantee progress.
struct ChunkRestoreFrameBudget {
    size_t maximum_chunks = 256;
    uint64_t maximum_bytes = 32ull * 1024ull * 1024ull;
    double maximum_milliseconds = 2.0;
    size_t admitted_chunks = 0;
    uint64_t admitted_bytes = 0;

    bool try_admit(uint64_t bytes, double elapsed_milliseconds) {
        if (admitted_chunks >= maximum_chunks) return false;
        if (admitted_chunks != 0 &&
            (elapsed_milliseconds >= maximum_milliseconds ||
             admitted_bytes >= maximum_bytes ||
             bytes > maximum_bytes - admitted_bytes)) return false;
        ++admitted_chunks;
        admitted_bytes += bytes;
        return true;
    }
};

// A resident=true snapshot was already validated (including Range Generation)
// in this update. No GPU state can change while the CPU budget plan is built.
// Never suppress an unload, pending upload, failure retry or restoration.
inline bool chunk_residency_update_required(bool validated_resident, bool desired) {
    return !(validated_resident && desired);
}

struct ChunkResidencyStatistics {
    uint64_t unloaded = 0;
    uint64_t queued_for_read = 0;
    uint64_t reading_artifact = 0;
    uint64_t ready_for_upload = 0;
    uint64_t uploading = 0;
    uint64_t resident = 0;
    uint64_t queued_for_eviction = 0;
    uint64_t failed = 0;
    uint64_t resident_bytes = 0;
    uint64_t reference_count = 0;
};

class ChunkResidencyManager {
public:
    explicit ChunkResidencyManager(uint64_t cooldown_frames = 300);

    bool register_chunk(
        const ChunkResidencyKey& key,
        ChunkArtifactRange artifact_range,
        std::string* error = nullptr);
    bool request_load(
        const ChunkResidencyKey& key,
        float priority,
        uint64_t frame,
        std::string* error = nullptr);
    bool begin_read(
        const ChunkResidencyKey& key,
        std::string* error = nullptr);
    bool complete_read(
        const ChunkResidencyKey& key,
        uint64_t decoded_bytes,
        std::string* error = nullptr);
    bool begin_upload(
        const ChunkResidencyKey& key,
        std::shared_ptr<GpuUploadTicket> ticket,
        GpuBufferRange gpu_range,
        std::string* error = nullptr);
    bool complete_upload(
        const ChunkResidencyKey& key,
        uint64_t resident_bytes,
        std::string* error = nullptr);
    bool cancel_load(
        const ChunkResidencyKey& key,
        std::string* error = nullptr);
    bool fail(
        const ChunkResidencyKey& key,
        std::string message,
        std::string* error = nullptr);

    bool retain(
        const ChunkResidencyKey& key,
        uint64_t frame,
        std::string* error = nullptr);
    bool release(
        const ChunkResidencyKey& key,
        std::string* error = nullptr);
    bool request_eviction(
        const ChunkResidencyKey& key,
        uint64_t frame,
        std::string* error = nullptr);
    bool complete_eviction(
        const ChunkResidencyKey& key,
        std::string* error = nullptr);

    std::optional<ChunkResidencyRecord> find(
        const ChunkResidencyKey& key) const;
    ChunkBudgetPlan plan_budget(
        std::vector<ChunkBudgetDemand> demands,
        uint64_t frame,
        const ChunkBudgetPolicy& policy = {}) const;
    const ChunkBudgetPlan& plan_budget(ChunkBudgetWorkingSet& working,
        uint64_t frame, const ChunkBudgetPolicy& policy = {}, bool force_rebuild = false) const;
    ChunkResidencyStatistics statistics() const;
    void clear();
    uint64_t cooldown_frames() const { return cooldown_frames_; }

    static bool legal_transition(
        ChunkResidencyState from,
        ChunkResidencyState to);

private:
    ChunkBudgetPlan build_budget_plan(const std::vector<ChunkBudgetDemand>& demands,
        uint64_t frame, const ChunkBudgetPolicy& policy, std::vector<size_t>& order,
        bool sort_required, uint64_t& next_recheck_frame,
        std::vector<size_t>* positions = nullptr) const;
    struct KeyHash {
        size_t operator()(const ChunkResidencyKey& key) const;
    };

    bool transition(
        ChunkResidencyRecord& record,
        ChunkResidencyState target,
        std::string* error);
    ChunkResidencyRecord* find_record(
        const ChunkResidencyKey& key,
        std::string* error);

    mutable std::mutex mutex_;
    uint64_t cooldown_frames_ = 300;
    std::unordered_map<
        ChunkResidencyKey,
        ChunkResidencyRecord,
        KeyHash> records_;
};

} // namespace sentwin::rhi::vulkan
