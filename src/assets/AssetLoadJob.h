#pragma once

#include "CpuAssetCache.h"
#include "AsyncRequestIdentity.h"
#include "../core/FrameDiagnosticsTasks.h"
#include "../core/ResourceWorkAdmission.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sentwin::assets {
struct AnimationAsset;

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
    // Immutable CPU values resolved by stable UUID; never borrowed editor objects.
    std::map<std::string, MaterialAsset> user_materials;
    std::map<std::string, std::filesystem::path> user_material_paths;
    uint64_t registry_generation = 0;
    AsyncRequestIdentity request_identity;
    std::chrono::steady_clock::time_point queued_at{};
    std::string generated_prefab_uuid;
};

struct ModelAssetLoadResult {
    std::shared_ptr<const SkeletonAsset> skeleton;
    std::vector<std::shared_ptr<const AnimationAsset>> animations;
    std::map<std::string, std::vector<std::string>> embedded_slots;
    // Built once on the worker; the consumer keeps this result const and never
    // performs a per-Mesh linear search or re-walks topology during publication.
    std::map<std::string, size_t> mesh_lookup;
    uint32_t chunk_count = 0, lod_count = 0, meshlet_count = 0;
    uint64_t vertex_count = 0, index_count = 0;
    uint64_t retained_payload_bytes = 0; // shared payload aliases, not disjoint process RAM
    CpuAssetCacheKey model_key;
    std::map<std::string, CpuAssetCacheKey> mesh_keys;
    uint64_t registry_generation = 0;
    AsyncRequestIdentity request_identity;
    std::shared_ptr<ModelAsset> model;
    std::vector<std::shared_ptr<MeshAsset>> meshes;
    std::vector<std::shared_ptr<MaterialAsset>> materials;
    std::map<std::string,MaterialAsset> source_materials;
    std::vector<std::shared_ptr<TextureAsset>> textures;
    ArtifactLoadStatistics statistics;
    double queue_wait_milliseconds = 0;
    std::chrono::steady_clock::time_point ready_at{};
    bool cache_hit = false;
    std::string error;
    std::vector<std::string> warnings;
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
    core::diagnostics::TaskTrace diagnostics;
    AssetLoadState state() const;
    float progress() const;
    void cancel();
    const std::string& asset_uuid() const;
    uint64_t retained_payload_bytes()const noexcept{return retained_payload_bytes_.load();}
    uint64_t ready_nanoseconds()const noexcept{return ready_nanoseconds_.load();}

private:
    friend class AssetLoadJob;
    friend class RegistryVerificationJob;
    friend class EnvironmentImportJob;
    std::string asset_uuid_;
    std::atomic<AssetLoadState> state_{AssetLoadState::Queued};
    std::atomic<float> progress_{0.0f};
    std::atomic_bool cancel_requested_{false};
    std::atomic<uint64_t> retained_payload_bytes_{0},ready_nanoseconds_{0};
    // Immutable after start_model, before the worker is launched.
    std::shared_ptr<core::ResourceWorkRequest> admission_;
};

class AssetLoadJob {
public:
    explicit AssetLoadJob(std::shared_ptr<core::ResourceWorkAdmission> admission=core::resource_work_admission())
        : admission_(std::move(admission)) {}
    ~AssetLoadJob();
    AssetLoadJob(const AssetLoadJob&) = delete;
    AssetLoadJob& operator=(const AssetLoadJob&) = delete;

    std::shared_ptr<AssetLoadTicket> start_model(
        CpuAssetCache& asset_cache,
        ModelAssetLoadRequest request,
        std::string* error = nullptr);
    // Backpressure preserves the original owner's descriptor, without a second
    // retry queue. The request is moved only after admission succeeds.
    std::shared_ptr<AssetLoadTicket> start_model_when_admitted(CpuAssetCache&, ModelAssetLoadRequest&,
        core::ResourceAdmissionError*, std::string* error=nullptr);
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
    static ModelAssetLoadResult prepare_model(CpuAssetCache*, std::shared_ptr<AssetLoadTicket>, ModelAssetLoadRequest);

    std::shared_ptr<AssetLoadTicket> ticket_;
    std::future<ModelAssetLoadResult> future_;
    std::shared_ptr<core::ResourceWorkAdmission> admission_;
};

class MeshChunkLoadTicket {
public:
    core::diagnostics::TaskTrace diagnostics;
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

} // namespace sentwin::assets
