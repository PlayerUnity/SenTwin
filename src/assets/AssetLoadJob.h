#pragma once

#include "CpuAssetCache.h"
#include "AsyncRequestIdentity.h"

#include <atomic>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace nexus::assets {

enum class AssetLoadState : uint8_t {
    Queued,
    Loading,
    ReadyToCommit,
    Completed,
    Failed,
    Cancelled,
};

const char* asset_load_state_name(AssetLoadState state);

struct ModelAssetLoadRequest {
    std::string model_uuid;
    std::filesystem::path model_artifact_path;
    std::map<std::string, std::filesystem::path> artifact_paths;
    uint64_t registry_generation = 0;
    AsyncRequestIdentity request_identity;
};

struct ModelAssetLoadResult {
    CpuAssetCacheKey model_key;
    std::map<std::string, CpuAssetCacheKey> mesh_keys;
    uint64_t registry_generation = 0;
    AsyncRequestIdentity request_identity;
    std::shared_ptr<ModelAsset> model;
    std::vector<std::shared_ptr<MeshAsset>> meshes;
    std::vector<std::shared_ptr<MaterialAsset>> materials;
    std::vector<std::shared_ptr<TextureAsset>> textures;
    ArtifactLoadStatistics statistics;
    bool cache_hit = false;
    std::string error;
};

struct MeshChunkLoadRequest {
    CpuAssetCacheKey mesh_key;
    std::filesystem::path mesh_artifact_path;
    uint32_t chunk_index = 0;
    uint64_t registry_generation = 0;
    AsyncRequestIdentity request_identity;
};

struct MeshChunkLoadResult {
    CpuAssetCacheKey mesh_key;
    uint32_t chunk_index = 0;
    uint64_t registry_generation = 0;
    AsyncRequestIdentity request_identity;
    MeshChunkArtifactPayload payload;
    ArtifactLoadStatistics statistics;
    bool payload_checksum_verified = false;
    std::string error;
};

class AssetLoadTicket {
public:
    AssetLoadState state() const;
    float progress() const;
    void cancel();
    const std::string& asset_uuid() const;

private:
    friend class AssetLoadJob;
    std::string asset_uuid_;
    std::atomic<AssetLoadState> state_{AssetLoadState::Queued};
    std::atomic<float> progress_{0.0f};
    std::atomic_bool cancel_requested_{false};
};

class AssetLoadJob {
public:
    AssetLoadJob() = default;
    ~AssetLoadJob();
    AssetLoadJob(const AssetLoadJob&) = delete;
    AssetLoadJob& operator=(const AssetLoadJob&) = delete;

    std::shared_ptr<AssetLoadTicket> start_model(
        CpuAssetCache& asset_cache,
        ModelAssetLoadRequest request,
        std::string* error = nullptr);
    bool result_ready() const;
    std::optional<ModelAssetLoadResult> take_result();
    std::shared_ptr<AssetLoadTicket> ticket() const { return ticket_; }
    void cancel();
    void mark_completed();
    void mark_failed();

private:
    static ModelAssetLoadResult run_model(
        CpuAssetCache* asset_cache,
        std::shared_ptr<AssetLoadTicket> ticket,
        ModelAssetLoadRequest request);

    std::shared_ptr<AssetLoadTicket> ticket_;
    std::future<ModelAssetLoadResult> future_;
};

class MeshChunkLoadTicket {
public:
    AssetLoadState state() const;
    float progress() const;
    void cancel();
    const std::string& mesh_uuid() const;
    uint32_t chunk_index() const;

private:
    friend class MeshChunkLoadJob;
    std::string mesh_uuid_;
    uint32_t chunk_index_ = 0;
    std::atomic<AssetLoadState> state_{AssetLoadState::Queued};
    std::atomic<float> progress_{0.0f};
    std::atomic_bool cancel_requested_{false};
};

class MeshChunkLoadJob {
public:
    MeshChunkLoadJob() = default;
    ~MeshChunkLoadJob();
    MeshChunkLoadJob(const MeshChunkLoadJob&) = delete;
    MeshChunkLoadJob& operator=(const MeshChunkLoadJob&) = delete;

    std::shared_ptr<MeshChunkLoadTicket> start(
        MeshChunkLoadRequest request,
        std::string* error = nullptr);
    bool result_ready() const;
    std::optional<MeshChunkLoadResult> take_result();
    std::shared_ptr<MeshChunkLoadTicket> ticket() const {
        return ticket_;
    }
    void cancel();
    void mark_completed();
    void mark_failed();

private:
    static MeshChunkLoadResult run(
        std::shared_ptr<MeshChunkLoadTicket> ticket,
        MeshChunkLoadRequest request);

    std::shared_ptr<MeshChunkLoadTicket> ticket_;
    std::future<MeshChunkLoadResult> future_;
};

bool validate_model_asset_load_commit(
    const ModelAssetLoadResult& result,
    const std::string& requested_uuid,
    uint64_t current_registry_generation,
    bool artifact_present,
    const CpuAssetCacheKey* current_key,
    std::string* error = nullptr,
    const AsyncRequestIdentity* current_request_identity = nullptr);

bool validate_mesh_chunk_load_commit(
    const MeshChunkLoadResult& result,
    const std::string& requested_mesh_uuid,
    uint32_t requested_chunk_index,
    uint64_t current_registry_generation,
    bool artifact_present,
    const CpuAssetCacheKey* current_key,
    std::string* error = nullptr,
    const AsyncRequestIdentity* current_request_identity = nullptr);

} // namespace nexus::assets
