#pragma once

#include "GpuMesh.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace nexus::rhi::vulkan {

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
    uint64_t resident_bytes = 0;
    uint64_t upload_count = 0;
    uint64_t eviction_count = 0;
    uint64_t active_entries = 0;
    uint64_t retired_entries = 0;
    uint64_t pending_upload_count = 0;
    uint64_t budget_bytes = 0;
    uint64_t reload_count = 0;
};

struct GpuMeshCleanupResult {
    uint64_t resources = 0;
    uint64_t bytes = 0;
};

class GpuMeshCache {
public:
    using Factory = std::function<std::shared_ptr<GpuMesh>()>;

    std::shared_ptr<GpuMesh> acquire(
        const GpuMeshCacheKey& key,
        uint64_t resident_bytes,
        uint64_t current_epoch,
        Factory factory,
        bool* cache_hit = nullptr);
    void invalidate(
        const std::string& mesh_uuid,
        uint64_t current_epoch,
        uint64_t safety_epochs = 3);
    GpuMeshCleanupResult collect_garbage(
        uint64_t completed_epoch,
        uint64_t maximum_resources = 16,
        uint64_t maximum_bytes = 64ull * 1024ull * 1024ull);
    void set_residency_budget(
        uint64_t budget_bytes,
        uint64_t cooldown_frames = 300);
    GpuMeshCleanupResult collect_unused(
        uint64_t current_epoch,
        uint64_t maximum_resources = 16,
        uint64_t maximum_bytes = 64ull * 1024ull * 1024ull);
    std::vector<std::shared_ptr<GpuMesh>> snapshot() const;
    uint64_t topology_generation() const;
    void clear();
    GpuMeshCacheStatistics statistics() const;

private:
    struct Entry {
        GpuMeshCacheKey key;
        std::shared_ptr<GpuMesh> mesh;
        uint64_t resident_bytes = 0;
        uint64_t retire_after_epoch = 0;
        uint64_t last_used_frame = 0;
    };
    void retire_stale_locked(
        const GpuMeshCacheKey& current_key,
        uint64_t retire_after_epoch);

    mutable std::mutex mutex_;
    uint64_t topology_generation_ = 1;
    std::map<GpuMeshCacheKey, Entry> active_;
    std::vector<Entry> retired_;
    GpuMeshCacheStatistics counters_;
    uint64_t budget_bytes_ = 1024ull * 1024ull * 1024ull;
    uint64_t cooldown_frames_ = 300;
    std::map<std::string, uint64_t> residency_evictions_;
};

} // namespace nexus::rhi::vulkan
