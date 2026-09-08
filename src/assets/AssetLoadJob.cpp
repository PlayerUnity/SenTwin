#include "AssetLoadJob.h"

#include "artifact/ModelArtifact.h"
#include "artifact/ModelContainerArtifact.h"

#include <algorithm>
#include <chrono>
#include <set>

namespace nexus::assets {

const char* asset_load_state_name(AssetLoadState state) {
    switch (state) {
    case AssetLoadState::Queued: return "Queued";
    case AssetLoadState::Loading: return "Loading";
    case AssetLoadState::ReadyToCommit: return "ReadyToCommit";
    case AssetLoadState::Completed: return "Completed";
    case AssetLoadState::Failed: return "Failed";
    case AssetLoadState::Cancelled: return "Cancelled";
    }
    return "Unknown";
}

AssetLoadState AssetLoadTicket::state() const {
    return state_.load();
}

float AssetLoadTicket::progress() const {
    return progress_.load();
}

void AssetLoadTicket::cancel() {
    cancel_requested_.store(true);
    AssetLoadState current = state_.load();
    while (current != AssetLoadState::Completed &&
           current != AssetLoadState::Failed &&
           current != AssetLoadState::Cancelled &&
           !state_.compare_exchange_weak(
               current, AssetLoadState::Cancelled)) {
    }
}

const std::string& AssetLoadTicket::asset_uuid() const {
    return asset_uuid_;
}

AssetLoadJob::~AssetLoadJob() {
    cancel();
    if (future_.valid()) future_.wait();
}

std::shared_ptr<AssetLoadTicket> AssetLoadJob::start_model(
    CpuAssetCache& asset_cache,
    ModelAssetLoadRequest request,
    std::string* error) {
    if (future_.valid()) {
        if (error) *error = "Asset load job is already active";
        return nullptr;
    }
    ticket_ = std::make_shared<AssetLoadTicket>();
    ticket_->asset_uuid_ = request.model_uuid;
    try {
        future_ = std::async(
            std::launch::async,
            &AssetLoadJob::run_model,
            &asset_cache,
            ticket_,
            std::move(request));
    } catch (const std::exception& exception) {
        ticket_->state_.store(AssetLoadState::Failed);
        if (error) *error = exception.what();
        return nullptr;
    }
    return ticket_;
}

bool AssetLoadJob::result_ready() const {
    return future_.valid() &&
        future_.wait_for(std::chrono::seconds(0)) ==
            std::future_status::ready;
}

std::optional<ModelAssetLoadResult> AssetLoadJob::take_result() {
    if (!result_ready()) return std::nullopt;
    return future_.get();
}

void AssetLoadJob::cancel() {
    if (ticket_) ticket_->cancel();
}

void AssetLoadJob::mark_completed() {
    if (ticket_) {
        ticket_->progress_.store(1.0f);
        ticket_->state_.store(AssetLoadState::Completed);
    }
}

void AssetLoadJob::mark_failed() {
    if (ticket_) ticket_->state_.store(AssetLoadState::Failed);
}

AssetLoadState MeshChunkLoadTicket::state() const {
    return state_.load();
}

float MeshChunkLoadTicket::progress() const {
    return progress_.load();
}

void MeshChunkLoadTicket::cancel() {
    cancel_requested_.store(true);
    AssetLoadState current = state_.load();
    while (current != AssetLoadState::Completed &&
           current != AssetLoadState::Failed &&
           current != AssetLoadState::Cancelled &&
           !state_.compare_exchange_weak(
               current, AssetLoadState::Cancelled)) {
    }
}

const std::string& MeshChunkLoadTicket::mesh_uuid() const {
    return mesh_uuid_;
}

uint32_t MeshChunkLoadTicket::chunk_index() const {
    return chunk_index_;
}

MeshChunkLoadJob::~MeshChunkLoadJob() {
    cancel();
    if (future_.valid()) future_.wait();
}

std::shared_ptr<MeshChunkLoadTicket> MeshChunkLoadJob::start(
    MeshChunkLoadRequest request,
    std::string* error) {
    if (future_.valid()) {
        if (error) *error = "Mesh Chunk load job is already active";
        return nullptr;
    }
    if (request.mesh_key.uuid.empty() ||
        request.mesh_key.content_hash.empty() ||
        request.mesh_key.artifact_format_version == 0 ||
        request.mesh_artifact_path.empty()) {
        if (error) *error = "Mesh Chunk load request is invalid";
        return nullptr;
    }
    ticket_ = std::make_shared<MeshChunkLoadTicket>();
    ticket_->mesh_uuid_ = request.mesh_key.uuid;
    ticket_->chunk_index_ = request.chunk_index;
    try {
        future_ = std::async(
            std::launch::async,
            &MeshChunkLoadJob::run,
            ticket_,
            std::move(request));
    } catch (const std::exception& exception) {
        ticket_->state_.store(AssetLoadState::Failed);
        if (error) *error = exception.what();
        return nullptr;
    }
    return ticket_;
}

bool MeshChunkLoadJob::result_ready() const {
    return future_.valid() &&
        future_.wait_for(std::chrono::seconds(0)) ==
            std::future_status::ready;
}

std::optional<MeshChunkLoadResult>
MeshChunkLoadJob::take_result() {
    if (!result_ready()) return std::nullopt;
    return future_.get();
}

void MeshChunkLoadJob::cancel() {
    if (ticket_) ticket_->cancel();
}

void MeshChunkLoadJob::mark_completed() {
    if (!ticket_) return;
    ticket_->progress_.store(1.0f);
    ticket_->state_.store(AssetLoadState::Completed);
}

void MeshChunkLoadJob::mark_failed() {
    if (ticket_) ticket_->state_.store(AssetLoadState::Failed);
}

MeshChunkLoadResult MeshChunkLoadJob::run(
    std::shared_ptr<MeshChunkLoadTicket> ticket,
    MeshChunkLoadRequest request) {
    MeshChunkLoadResult result;
    result.mesh_key = request.mesh_key;
    result.chunk_index = request.chunk_index;
    result.registry_generation = request.registry_generation;
    result.request_identity = request.request_identity;
    const auto cancelled = [&]() {
        if (!ticket->cancel_requested_.load()) return false;
        ticket->state_.store(AssetLoadState::Cancelled);
        result.error = "Mesh Chunk load was cancelled";
        return true;
    };
    try {
        if (cancelled()) return result;
        ticket->state_.store(AssetLoadState::Loading);
        ticket->progress_.store(0.1f);

        ArtifactIdentity identity;
        if (!read_artifact_identity(
                request.mesh_artifact_path,
                identity,
                &result.error)) {
            if (cancelled()) return result;
            ticket->state_.store(AssetLoadState::Failed);
            return result;
        }
        if (cancelled()) return result;
        if (identity.header.asset_type != AssetType::Mesh ||
            identity.uuid != request.mesh_key.uuid) {
            result.error =
                "Mesh Artifact UUID does not match Chunk request";
            ticket->state_.store(AssetLoadState::Failed);
            return result;
        }
        if (identity.header.format_version !=
                request.mesh_key.artifact_format_version) {
            result.error =
                "Mesh Artifact version changed while Chunk was queued";
            ticket->state_.store(AssetLoadState::Failed);
            return result;
        }
        if (cancelled()) return result;
        ticket->progress_.store(0.25f);
        if (!ModelArtifactReader::read_chunk(
                request.mesh_artifact_path,
                request.chunk_index,
                result.payload,
                &result.error,
                &result.statistics)) {
            if (cancelled()) return result;
            ticket->state_.store(AssetLoadState::Failed);
            return result;
        }
        result.payload_checksum_verified = true;
        ticket->progress_.store(0.9f);
        if (cancelled()) return result;
        AssetLoadState expected = AssetLoadState::Loading;
        if (!ticket->state_.compare_exchange_strong(
                expected, AssetLoadState::ReadyToCommit)) {
            if (expected == AssetLoadState::Cancelled ||
                ticket->cancel_requested_.load()) {
                ticket->state_.store(AssetLoadState::Cancelled);
                result.error = "Mesh Chunk load was cancelled";
                return result;
            }
            result.error =
                "Mesh Chunk load entered an unexpected state";
            ticket->state_.store(AssetLoadState::Failed);
        }
        return result;
    } catch (const std::exception& exception) {
        result.error = exception.what();
        ticket->state_.store(AssetLoadState::Failed);
        return result;
    } catch (...) {
        result.error = "Unknown exception in background Mesh Chunk load";
        ticket->state_.store(AssetLoadState::Failed);
        return result;
    }
}

ModelAssetLoadResult AssetLoadJob::run_model(
    CpuAssetCache* asset_cache,
    std::shared_ptr<AssetLoadTicket> ticket,
    ModelAssetLoadRequest request) {
    ModelAssetLoadResult result;
    const auto load_started = std::chrono::steady_clock::now();
    result.registry_generation = request.registry_generation;
    result.request_identity = request.request_identity;
    auto cancelled = [&]() {
        if (!ticket->cancel_requested_.load()) return false;
        ticket->state_.store(AssetLoadState::Cancelled);
        result.error = "Asset load was cancelled";
        return true;
    };
    try {
        if (cancelled()) return result;
        ticket->state_.store(AssetLoadState::Loading);
        ticket->progress_.store(0.05f);
        const auto header_started = std::chrono::steady_clock::now();
        bool model_hit = false;
        ArtifactFileSnapshot model_snapshot;
        ArtifactFileReadMetrics identity_metrics;
        const bool snapshot_read = acquire_artifact_file_snapshot(
            request.model_artifact_path, model_snapshot,
            &identity_metrics, &result.error);
        ArtifactIdentity model_identity;
        const bool identity_read = snapshot_read && read_artifact_identity(
            model_snapshot, model_identity, &result.error);
        const bool is_container = identity_read &&
            model_identity.header.format_version ==
                kModelContainerArtifactFormatVersion;
        if (identity_read && !is_container) {
            result.error = "Model Artifact format v" +
                std::to_string(model_identity.header.format_version) +
                " is outdated; Reimport required to generate Model "
                "Container format v" +
                std::to_string(kModelContainerArtifactFormatVersion);
            ticket->state_.store(AssetLoadState::Failed);
            return result;
        }
        ModelContainerPackage container;
        if (is_container) {
            ModelContainerReadStatistics container_statistics;
            if (!ModelContainerIndexReader::read(
                    request.model_artifact_path, container,
                    &container_statistics, &result.error)) {
                ticket->state_.store(AssetLoadState::Failed);
                return result;
            }
            ticket->progress_.store(0.12f);
            if (cancelled()) return result;
            if (!unpack_model_container_model(
                    container, result.model, &result.error)) {
                ticket->state_.store(AssetLoadState::Failed);
                return result;
            }
            ticket->progress_.store(0.18f);
            if (cancelled()) return result;
            if (!unpack_model_container_meshes(
                    container, result.meshes, &result.error)) {
                ticket->state_.store(AssetLoadState::Failed);
                return result;
            }
            ticket->progress_.store(0.24f);
            if (cancelled()) return result;
            result.statistics.file_open_count +=
                identity_metrics.file_open_count +
                container_statistics.file.file_open_count;
            result.statistics.read_call_count +=
                identity_metrics.read_call_count +
                container_statistics.file.read_call_count;
            result.statistics.read_bytes +=
                identity_metrics.read_bytes +
                container_statistics.file.read_bytes;
            result.statistics.file_bytes_read +=
                identity_metrics.read_bytes +
                container_statistics.file.read_bytes;
            result.statistics.file_read_milliseconds +=
                identity_metrics.file_read_milliseconds +
                container_statistics.file.file_read_milliseconds;
            result.statistics.file_cache_hit =
                identity_metrics.cache_hit ||
                container_statistics.file.cache_hit;
            result.statistics.content_hash_validation_cache_hit =
                container_statistics.checksum_cache_hit;
            result.statistics.payload_range_request_count +=
                container_statistics.payload_range_request_count;
            result.statistics.merged_payload_read_count +=
                container_statistics.merged_payload_read_count;
            result.statistics.payload_read_bytes +=
                container_statistics.payload_read_bytes;
        }
        if (!result.model) {
            ticket->state_.store(AssetLoadState::Failed);
            return result;
        }
        if (result.model->handle.uuid != request.model_uuid ||
            !asset_cache->artifact_key(
                request.model_artifact_path,
                AssetType::Model,
                result.model_key,
                &result.error)) {
            if (result.error.empty())
                result.error = "Loaded Model UUID does not match request";
            ticket->state_.store(AssetLoadState::Failed);
            return result;
        }
        result.cache_hit = is_container ? false : model_hit;
        result.statistics.header_read_milliseconds +=
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() -
                header_started).count();
        ticket->progress_.store(0.25f);

        const float dependency_count = static_cast<float>(
            std::max<size_t>(1, result.model->mesh_refs.size() +
                result.model->material_refs.size()));
        size_t completed_dependencies = 0;
        for (const AssetHandle& mesh_ref : result.model->mesh_refs) {
            if (cancelled()) return result;
            if (is_container) {
                CpuAssetCacheKey mesh_key = result.model_key;
                mesh_key.uuid = mesh_ref.uuid;
                result.mesh_keys.emplace(mesh_ref.uuid,
                    std::move(mesh_key));
                ++completed_dependencies;
                ticket->progress_.store(
                    0.25f + 0.55f * completed_dependencies /
                        dependency_count);
                continue;
            }
            const auto low_lod_started =
                std::chrono::steady_clock::now();
            const auto path = request.artifact_paths.find(mesh_ref.uuid);
            if (path == request.artifact_paths.end()) {
                result.error = "Missing Mesh Artifact uuid='" +
                    mesh_ref.uuid + "'";
                ticket->state_.store(AssetLoadState::Failed);
                return result;
            }
            bool mesh_hit = false;
            auto mesh = asset_cache->load_mesh(
                path->second, &result.statistics, &mesh_hit, &result.error);
            if (!mesh) {
                ticket->state_.store(AssetLoadState::Failed);
                return result;
            }
            result.cache_hit = result.cache_hit && mesh_hit;
            result.meshes.push_back(std::move(mesh));
            result.statistics.low_lod_read_milliseconds +=
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() -
                    low_lod_started).count();
            CpuAssetCacheKey mesh_key;
            if (!asset_cache->artifact_key(
                    path->second,
                    AssetType::Mesh,
                    mesh_key,
                    &result.error)) {
                ticket->state_.store(AssetLoadState::Failed);
                return result;
            }
            result.mesh_keys.emplace(mesh_ref.uuid, std::move(mesh_key));
            ++completed_dependencies;
            ticket->progress_.store(
                0.25f + 0.55f * completed_dependencies / dependency_count);
        }
        std::set<std::string> loaded_textures;
        for (const AssetHandle& material_ref : result.model->material_refs) {
            if (cancelled()) return result;
            const auto path = request.artifact_paths.find(material_ref.uuid);
            if (path == request.artifact_paths.end()) continue;
            auto material = std::make_shared<MaterialAsset>();
            if (!ModelArtifactReader::read(
                    path->second, *material, &result.error)) {
                ticket->state_.store(AssetLoadState::Failed);
                return result;
            }
            for (const auto& binding : material->textures) {
                if (!loaded_textures.insert(
                        binding.texture_ref.uuid).second) continue;
                const auto texture_path =
                    request.artifact_paths.find(binding.texture_ref.uuid);
                if (texture_path == request.artifact_paths.end()) continue;
                auto texture = std::make_shared<TextureAsset>();
                if (!ModelArtifactReader::read(
                        texture_path->second, *texture, &result.error)) {
                    ticket->state_.store(AssetLoadState::Failed);
                    return result;
                }
                result.textures.push_back(std::move(texture));
            }
            result.materials.push_back(std::move(material));
            ++completed_dependencies;
            ticket->progress_.store(
                0.25f + 0.55f * completed_dependencies / dependency_count);
        }
        if (cancelled()) return result;
        result.statistics.cpu_load_total_milliseconds =
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - load_started).count();
        ticket->progress_.store(0.9f);
        ticket->state_.store(AssetLoadState::ReadyToCommit);
        return result;
    } catch (const std::exception& exception) {
        result.error = exception.what();
        ticket->state_.store(AssetLoadState::Failed);
        return result;
    } catch (...) {
        result.error = "Unknown exception in background Asset load";
        ticket->state_.store(AssetLoadState::Failed);
        return result;
    }
}

bool validate_model_asset_load_commit(
    const ModelAssetLoadResult& result,
    const std::string& requested_uuid,
    uint64_t current_registry_generation,
    bool artifact_present,
    const CpuAssetCacheKey* current_key,
    std::string* error,
    const AsyncRequestIdentity* current_request_identity) {
    auto reject = [&](const char* message) {
        if (error) *error = message;
        return false;
    };
    if (!result.model || !result.error.empty())
        return reject("Background Asset load did not produce a valid result");
    if (current_request_identity) {
        const auto identity = validate_async_request_identity(
            result.request_identity, *current_request_identity);
        if (!identity.success()) return reject(identity.diagnostic.c_str());
    }
    if (!artifact_present || current_key == nullptr)
        return reject("Asset was deleted while loading");
    if (result.registry_generation != current_registry_generation)
        return reject("Registry generation changed while loading");
    if (result.model_key.uuid != requested_uuid ||
        current_key->uuid != requested_uuid)
        return reject("Asset UUID changed while loading");
    if (current_key->artifact_format_version !=
            result.model_key.artifact_format_version ||
        current_key->content_hash != result.model_key.content_hash)
        return reject("Artifact format or content changed while loading");
    return true;
}

bool validate_mesh_chunk_load_commit(
    const MeshChunkLoadResult& result,
    const std::string& requested_mesh_uuid,
    uint32_t requested_chunk_index,
    uint64_t current_registry_generation,
    bool artifact_present,
    const CpuAssetCacheKey* current_key,
    std::string* error,
    const AsyncRequestIdentity* current_request_identity) {
    const auto reject = [&](const char* message) {
        if (error) *error = message;
        return false;
    };
    if (!result.error.empty() ||
        !result.payload_checksum_verified ||
        result.payload.indices.empty() ||
        result.payload.vertices.positions.empty())
        return reject(
            "Background Mesh Chunk load did not produce a valid result");
    if (current_request_identity) {
        const auto identity = validate_async_request_identity(
            result.request_identity, *current_request_identity);
        if (!identity.success()) return reject(identity.diagnostic.c_str());
    }
    if (!artifact_present || current_key == nullptr)
        return reject("Mesh Asset was deleted while Chunk was loading");
    if (result.registry_generation != current_registry_generation)
        return reject("Registry generation changed while Chunk was loading");
    if (result.mesh_key.uuid != requested_mesh_uuid ||
        current_key->uuid != requested_mesh_uuid)
        return reject("Mesh UUID changed while Chunk was loading");
    if (result.chunk_index != requested_chunk_index)
        return reject("Chunk index changed while loading");
    if (result.mesh_key.artifact_format_version !=
            current_key->artifact_format_version)
        return reject("Mesh Artifact version changed while Chunk was loading");
    if (result.mesh_key.content_hash != current_key->content_hash)
        return reject("Mesh Artifact content changed while Chunk was loading");
    return true;
}

} // namespace nexus::assets
