#pragma once

#include "GpuMesh.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace sentwin::rhi::vulkan {

inline constexpr uint32_t kGpuMeshLayoutVersion = 4;

struct GpuMeshCacheKey {
    std::string mesh_uuid;
    std::string artifact_version;
    uint32_t gpu_layout_version = kGpuMeshLayoutVersion;

    auto operator<=>(const GpuMeshCacheKey&) const = default;
};

struct GpuMeshCacheStatistics {
    uint64_t cache_hits = 0;
    uint64_t cache_misses = 0;
    uint64_t reference_count = 0;
    bool references_sampled = false;
    // Compatibility: resident_bytes is the admitted payload estimate, NOT live
    // Vulkan allocation bytes. The existing page pool owns actual allocation metrics.
    uint64_t resident_bytes = 0;
    uint64_t active_estimated_bytes = 0, retired_estimated_bytes = 0;
    uint64_t recorded_allocation_bytes = 0; // Mesh ranges/buffers, excludes reserved page capacity
    uint64_t upload_count = 0;
    uint64_t eviction_count = 0;
    uint64_t active_entries = 0;
    uint64_t retired_entries = 0;
    // Not a job/ticket count: Unloaded and Failed chunks also make upload_complete false.
    uint64_t not_fully_resident_count = 0;
    bool residency_sampled = false;
    uint64_t pending_upload_count = 0, pending_ticket_count = 0;
    bool accounting_valid = true;
    uint64_t budget_bytes = 0;
    uint64_t reload_count = 0;
    uint64_t stale_version_checks = 0;
};

struct GpuMeshCleanupResult {
    uint64_t resources = 0;
    uint64_t bytes = 0;
    uint64_t inspected = 0;
};

class GpuMeshCache {
public:
    using Factory = std::function<std::shared_ptr<GpuMesh>()>;
    static constexpr uint64_t kMaximumMaintenanceChecks = 64;
    GpuMeshCache();
    ~GpuMeshCache();

    std::shared_ptr<GpuMesh> acquire(
        const GpuMeshCacheKey& key,
        uint64_t resident_bytes,
        uint64_t current_epoch,
        Factory factory,
        bool* cache_hit = nullptr);
    // Exact version, including a retired entry still leased by a live render
    // snapshot. Never substitute the newest mesh with the same UUID.
    std::shared_ptr<GpuMesh> find(const GpuMeshCacheKey& key) const;
    void invalidate(
        const std::string& mesh_uuid,
        uint64_t current_epoch,
        uint64_t safety_epochs = 3);
    GpuMeshCleanupResult collect_garbage(
        uint64_t completed_epoch,
        uint64_t maximum_resources = 16,
        uint64_t maximum_bytes = 64ull * 1024ull * 1024ull,
        uint64_t maximum_checks = kMaximumMaintenanceChecks);
    void set_residency_budget(
        uint64_t budget_bytes,
        uint64_t cooldown_frames = 300);
    GpuMeshCleanupResult collect_unused(
        uint64_t current_epoch,
        uint64_t maximum_resources = 16,
        uint64_t maximum_bytes = 64ull * 1024ull * 1024ull,
        uint64_t maximum_checks = kMaximumMaintenanceChecks);
    std::vector<std::shared_ptr<GpuMesh>> snapshot() const;
    uint64_t topology_generation() const;
    void clear();
    GpuMeshCacheStatistics statistics() const;
    uint64_t active_entries() const;
    GpuMeshCacheStatistics detailed_statistics() const; // explicit O(N), never a UI polling path
    bool debug_validate() const; // full recomputation, no upload polling; test/explicit diagnostic only
    GpuMeshDiagnosticSnapshot diagnostic_snapshot() const; // on demand, never a cheap statistics accessor

private:
    struct Accounting;
    struct UploadSubscription;
    struct StorageKey {
        GpuMeshCacheKey key;
        uint64_t token=0; // monotonic cache admission, not an address or display identity
        auto operator<=>(const StorageKey&) const=default;
    };
    struct Entry {
        std::shared_ptr<GpuMesh> mesh;
        std::shared_ptr<UploadSubscription> uploads;
        uint64_t resident_bytes = 0;
        uint64_t retire_after_epoch = 0;
        uint64_t last_used_frame = 0;
    };
    using Storage=std::map<StorageKey,Entry>;
    void retire_locked(Storage::iterator,uint64_t retire_after_epoch);
    GpuMeshCacheStatistics statistics_locked() const;
    void retire_stale_locked(
        const GpuMeshCacheKey& current_key,
        uint64_t retire_after_epoch);

    mutable std::mutex mutex_;
    uint64_t topology_generation_ = 1;
    Storage active_, retired_;
    std::optional<StorageKey> active_cursor_, retired_cursor_;
    uint64_t active_bytes_=0, retired_bytes_=0, next_token_=1, mutation_generation_=1;
    std::shared_ptr<Accounting> accounting_;
    std::map<GpuMeshCacheKey,std::weak_ptr<std::mutex>> admission_gates_;
    GpuMeshCacheStatistics counters_;
    uint64_t budget_bytes_ = 1024ull * 1024ull * 1024ull;
    uint64_t cooldown_frames_ = 300;
    std::map<std::string, uint64_t> residency_evictions_;
};

} // namespace sentwin::rhi::vulkan
