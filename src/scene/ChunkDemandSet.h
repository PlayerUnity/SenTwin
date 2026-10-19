#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>

enum class ChunkDemandSource : uint8_t {
    SceneInstance,
    PendingUpload,
    Preload,
};

struct ChunkDemandMeshKey {
    std::string mesh_uuid;
    uint32_t gpu_layout_version = 0;
    uintptr_t fallback_identity = 0;

    std::string value() const;
};

struct ChunkDemandSetStatistics {
    uint64_t active_demand_meshes = 0;
    uint64_t warm_cached_meshes = 0;
    uint64_t chunk_candidates = 0;
    uint64_t scene_sources = 0;
    uint64_t pending_sources = 0;
    uint64_t preload_sources = 0;
};

class ChunkDemandSet {
public:
    void begin_frame(uint64_t warm_cache_entries);
    void reuse_frame(uint64_t warm_cache_entries);
    bool add(
        const ChunkDemandMeshKey& key,
        size_t chunk_count,
        ChunkDemandSource source,
        bool source_active = true);
    bool contains(const ChunkDemandMeshKey& key) const;
    const ChunkDemandSetStatistics& statistics() const {
        return statistics_;
    }

private:
    std::unordered_map<std::string, size_t> chunk_counts_;
    uint64_t warm_cache_entries_ = 0;
    ChunkDemandSetStatistics statistics_;
};
