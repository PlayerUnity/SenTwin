#pragma once

#include "artifact/ModelArtifact.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>

namespace nexus::assets {

struct CpuAssetCacheKey {
    std::string uuid;
    uint32_t artifact_format_version = 0;
    std::string content_hash;

    auto operator<=>(const CpuAssetCacheKey&) const = default;
};

struct CpuAssetCacheStatistics {
    uint64_t cache_hits = 0;
    uint64_t cache_misses = 0;
    uint64_t load_count = 0;
    uint64_t resident_bytes = 0;
    uint64_t model_resident_bytes = 0;
    uint64_t mesh_resident_bytes = 0;
    uint64_t eviction_count = 0;
    uint64_t model_entries = 0;
    uint64_t mesh_entries = 0;
    uint64_t reference_count = 0;
    uint64_t pending_upload_count = 0;
    uint64_t budget_bytes = 0;
    uint64_t reload_count = 0;
};

class CpuAssetCache {
public:
    std::shared_ptr<ModelAsset> load_model(
        const std::filesystem::path& artifact_path,
        ArtifactLoadStatistics* load_statistics = nullptr,
        bool* cache_hit = nullptr,
        std::string* error = nullptr);
    std::shared_ptr<MeshAsset> load_mesh(
        const std::filesystem::path& artifact_path,
        ArtifactLoadStatistics* load_statistics = nullptr,
        bool* cache_hit = nullptr,
        std::string* error = nullptr);

    void invalidate(const std::string& asset_uuid);
    void set_residency_budget(
        uint64_t mesh_budget_bytes,
        uint64_t cooldown_frames = 300);
    void set_current_frame(uint64_t frame);
    uint64_t collect_unused(
        uint64_t current_frame,
        uint64_t maximum_resources = 16,
        uint64_t maximum_bytes = 64ull * 1024ull * 1024ull);
    void clear();
    CpuAssetCacheStatistics statistics() const;
    bool artifact_key(
        const std::filesystem::path& artifact_path,
        AssetType expected_type,
        CpuAssetCacheKey& key,
        std::string* error = nullptr);

private:
    struct ModelEntry {
        std::shared_ptr<ModelAsset> asset;
        uint64_t resident_bytes = 0;
        uint64_t last_used_frame = 0;
    };
    struct MeshEntry {
        std::shared_ptr<MeshAsset> asset;
        uint64_t resident_bytes = 0;
        uint64_t last_used_frame = 0;
    };

    struct PathIdentity {
        uint64_t file_size = 0;
        std::filesystem::file_time_type write_time{};
        CpuAssetCacheKey key;
    };

    bool make_key(
        const std::filesystem::path& artifact_path,
        AssetType expected_type,
        CpuAssetCacheKey& key,
        std::string* error);
    void evict_stale_locked(const CpuAssetCacheKey& current_key);

    mutable std::mutex mutex_;
    std::map<CpuAssetCacheKey, ModelEntry> models_;
    std::map<CpuAssetCacheKey, MeshEntry> meshes_;
    std::map<std::filesystem::path, PathIdentity> path_identities_;
    std::set<std::string> residency_evicted_uuids_;
    CpuAssetCacheStatistics statistics_;
    uint64_t current_frame_ = 0;
    uint64_t mesh_budget_bytes_ = 512ull * 1024ull * 1024ull;
    uint64_t cooldown_frames_ = 300;
};

} // namespace nexus::assets
