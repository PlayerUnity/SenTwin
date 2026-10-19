#include "ChunkDemandSet.h"

#include <algorithm>

std::string ChunkDemandMeshKey::value() const {
    const std::string identity = mesh_uuid.empty()
        ? "ptr:" + std::to_string(fallback_identity)
        : "uuid:" + mesh_uuid;
    return identity + ":layout:" +
        std::to_string(gpu_layout_version);
}

void ChunkDemandSet::begin_frame(uint64_t warm_cache_entries) {
    chunk_counts_.clear();
    warm_cache_entries_ = warm_cache_entries;
    statistics_ = {};
    statistics_.warm_cached_meshes = warm_cache_entries;
}

void ChunkDemandSet::reuse_frame(uint64_t warm_cache_entries) {
    warm_cache_entries_ = warm_cache_entries;
    statistics_.warm_cached_meshes = warm_cache_entries > statistics_.active_demand_meshes
        ? warm_cache_entries - statistics_.active_demand_meshes : 0;
}

bool ChunkDemandSet::add(
    const ChunkDemandMeshKey& key,
    size_t chunk_count,
    ChunkDemandSource source,
    bool source_active) {
    if (!source_active || chunk_count == 0) return false;
    switch (source) {
    case ChunkDemandSource::SceneInstance:
        ++statistics_.scene_sources;
        break;
    case ChunkDemandSource::PendingUpload:
        ++statistics_.pending_sources;
        break;
    case ChunkDemandSource::Preload:
        ++statistics_.preload_sources;
        break;
    }
    const auto [iterator, inserted] =
        chunk_counts_.emplace(key.value(), chunk_count);
    (void)iterator;
    if (!inserted) return false;
    ++statistics_.active_demand_meshes;
    statistics_.chunk_candidates += chunk_count;
    statistics_.warm_cached_meshes =
        warm_cache_entries_ > statistics_.active_demand_meshes
        ? warm_cache_entries_ - statistics_.active_demand_meshes
        : 0;
    return true;
}

bool ChunkDemandSet::contains(
    const ChunkDemandMeshKey& key) const {
    return chunk_counts_.contains(key.value());
}
