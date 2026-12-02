#pragma once

#include "artifact/ModelArtifact.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>

namespace sentwin::assets {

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
    bool references_sampled = false;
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
        uint64_t maximum_bytes = 64ull * 1024ull * 1024ull,
        uint64_t maximum_checks = 64);
    void clear();
    CpuAssetCacheStatistics statistics() const;
    // Explicit diagnostic only. Normal status/Profiler reads never walk entries.
    CpuAssetCacheStatistics detailed_statistics() const;
    bool debug_validate() const;
    // Same payload accounting as cache residency. May walk topology: worker/
    // explicit diagnostics only, never re-walk a result on each deferred frame.
    static uint64_t payload_bytes(const ModelAsset&);
    static uint64_t payload_bytes(const MeshAsset&);
    bool artifact_key(
        const std::filesystem::path& artifact_path,
        AssetType expected_type,
        CpuAssetCacheKey& key,
        std::string* error = nullptr);
    bool artifact_key(const ArtifactFileSnapshot& snapshot, AssetType expected_type,
        CpuAssetCacheKey& key, std::string* error = nullptr);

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
        AssetType type = AssetType::Unknown;
    };

    bool make_key(
        const std::filesystem::path& artifact_path,
        AssetType expected_type,
        CpuAssetCacheKey& key,
        std::string* error, ArtifactLoadStatistics* statistics = nullptr,
        const ArtifactFileSnapshot* snapshot = nullptr);
    std::shared_ptr<std::mutex> request_gate(const std::filesystem::path& path);
    bool invalidated_locked(uint64_t revision, const std::string& uuid) const;
    template<class Asset> std::shared_ptr<Asset> load_cached(const std::filesystem::path& path,
        ArtifactLoadStatistics* statistics, bool* cache_hit, std::string* error);
    void evict_stale_locked(const CpuAssetCacheKey& current_key);
    void remove_bytes_locked(uint64_t bytes, bool mesh);

    mutable std::mutex mutex_;
    std::map<CpuAssetCacheKey, ModelEntry> models_;
    std::map<CpuAssetCacheKey, MeshEntry> meshes_;
    std::map<std::filesystem::path, PathIdentity> path_identities_;
    std::map<std::filesystem::path, std::weak_ptr<std::mutex>> request_gates_;
    std::map<std::string, uint64_t> invalidated_uuids_;
    uint64_t revision_ = 0, clear_revision_ = 0;
    std::set<std::string> residency_evicted_uuids_;
    CpuAssetCacheStatistics statistics_;
    uint64_t current_frame_ = 0;
    uint64_t mesh_budget_bytes_ = 512ull * 1024ull * 1024ull;
    uint64_t cooldown_frames_ = 300;
    std::optional<CpuAssetCacheKey> eviction_cursor_;
};

} // namespace sentwin::assets
