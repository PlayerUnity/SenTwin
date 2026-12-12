#include "AssetLoadJob.h"
#include "model/PublishedSkinBinding.h"
#include "model/AnimationAsset.h"

#include "artifact/ModelArtifact.h"
#include "artifact/ModelContainerArtifact.h"
#include "MaterialAssetSerializer.h"

#include <algorithm>
#include <chrono>
#include <set>

namespace sentwin::assets {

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
    diagnostics.cancel_requested();
    cancel_requested_.store(true);
    if(admission_)admission_->cancel();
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
    return start_model_when_admitted(asset_cache,request,nullptr,error);
}

std::shared_ptr<AssetLoadTicket> AssetLoadJob::start_model_when_admitted(CpuAssetCache& asset_cache,
    ModelAssetLoadRequest& request,core::ResourceAdmissionError* rejection,std::string* error) {
    if(rejection)*rejection=core::ResourceAdmissionError::None;
    if (future_.valid()) {
        if (error) *error = "Asset load job is already active";
        return nullptr;
    }
    ticket_ = std::make_shared<AssetLoadTicket>();
    ticket_->asset_uuid_ = request.model_uuid;
    core::ResourceWorkSpec work;work.kind=core::ResourceWorkKind::ModelRead;
    work.project=core::diagnostics::diagnostic_identity(request.request_identity.project_uuid.c_str());
    work.operation=request.request_identity.scene_generation;work.generation=request.request_identity.request_generation;
    work.descriptor_bytes=sizeof(request)+request.model_uuid.capacity()+request.model_artifact_path.native().capacity()*sizeof(std::filesystem::path::value_type);
    const auto& identity=request.request_identity;
    work.descriptor_bytes+=identity.project_uuid.capacity()+identity.scene_identity.capacity()+identity.game_object_id.capacity()+identity.asset_uuid.capacity();
    for(const auto& [id,path]:request.artifact_paths)work.descriptor_bytes+=sizeof(std::pair<const std::string,std::filesystem::path>)+64+id.capacity()+path.native().capacity()*sizeof(std::filesystem::path::value_type);
    for(const auto& [id,path]:request.user_material_paths)work.descriptor_bytes+=sizeof(std::pair<const std::string,std::filesystem::path>)+64+id.capacity()+path.native().capacity()*sizeof(std::filesystem::path::value_type);
    for(const auto& [id,material]:request.user_materials){
        work.descriptor_bytes+=sizeof(material)+64+id.capacity()+material.name.capacity()+material.handle.uuid.capacity()+material.textures.capacity()*sizeof(MaterialTextureBinding);
        for(const auto& binding:material.textures)work.descriptor_bytes+=binding.texture_ref.uuid.capacity();
    }
    // The container's expanded/cache/allocator peak is not yet predictable.
    // Charge the explicit conservative unknown class, never file size as RAM.
    core::ResourceAdmissionError admission_error;
    ticket_->admission_=admission_->request(work,&admission_error);
    if(!ticket_->admission_){
        if(rejection)*rejection=admission_error;
        ticket_->state_.store(admission_error==core::ResourceAdmissionError::QueueCapacity?AssetLoadState::Queued:AssetLoadState::Failed);
        if(error)*error=std::string("Model resource admission rejected: ")+core::resource_admission_error_name(admission_error);
        return nullptr;
    }
    ticket_->diagnostics.queue(core::diagnostics::TaskType::ModelLoad,
        {core::diagnostics::diagnostic_identity(request.request_identity.project_uuid.c_str()),
         request.request_identity.scene_generation, 0, request.request_identity.request_generation}, UINT64_MAX,
        request.queued_at == std::chrono::steady_clock::time_point{} ? 0 : static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(request.queued_at.time_since_epoch()).count()));
    if (request.queued_at == std::chrono::steady_clock::time_point{})
        request.queued_at = std::chrono::steady_clock::now();
    try {
        future_ = std::async(
            std::launch::async,
            &AssetLoadJob::run_model,
            &asset_cache,
            ticket_,
            std::move(request));
    } catch (const std::exception& exception) {
        ticket_->admission_->cancel();
        ticket_->state_.store(AssetLoadState::Failed);
        ticket_->diagnostics.finish(core::diagnostics::TaskState::Failed, core::diagnostics::TaskReason::DataOrIoError);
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
    auto result = future_.get();
    if (ticket_ && ticket_->state() == AssetLoadState::Cancelled)
        ticket_->diagnostics.finish(core::diagnostics::TaskState::Cancelled,core::diagnostics::TaskReason::UserOrLifecycle);
    return result;
}

void AssetLoadJob::cancel() {
    if (ticket_) ticket_->cancel();
}

void AssetLoadJob::mark_completed() {
    if (ticket_) {
        if(ticket_->admission_)ticket_->admission_->release_retained();
        ticket_->diagnostics.finish(core::diagnostics::TaskState::Completed);
        ticket_->progress_.store(1.0f);
        ticket_->state_.store(AssetLoadState::Completed);
    }
}

void AssetLoadJob::mark_failed() {
    if(ticket_&&ticket_->admission_)ticket_->admission_->release_retained();
    if (ticket_) { ticket_->state_.store(AssetLoadState::Failed);
        ticket_->diagnostics.finish(core::diagnostics::TaskState::Failed, core::diagnostics::TaskReason::PublicationRejected); }
}

AssetLoadState MeshChunkLoadTicket::state() const {
    return state_.load();
}

float MeshChunkLoadTicket::progress() const {
    return progress_.load();
}

void MeshChunkLoadTicket::cancel() {
    diagnostics.cancel_requested();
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
    ticket_->diagnostics.queue(core::diagnostics::TaskType::ChunkRead,
        {core::diagnostics::diagnostic_identity(request.request_identity.project_uuid.c_str()), request.request_identity.scene_generation,
         0, request.request_identity.request_generation});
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
    auto result = future_.get();
    if (ticket_ && ticket_->state() == AssetLoadState::Cancelled)
        ticket_->diagnostics.finish(core::diagnostics::TaskState::Cancelled,core::diagnostics::TaskReason::UserOrLifecycle);
    return result;
}

void MeshChunkLoadJob::cancel() {
    if (ticket_) ticket_->cancel();
}

void MeshChunkLoadJob::mark_completed() {
    if (!ticket_) return;
    ticket_->diagnostics.finish(core::diagnostics::TaskState::Completed);
    ticket_->progress_.store(1.0f);
    ticket_->state_.store(AssetLoadState::Completed);
}

void MeshChunkLoadJob::mark_failed() {
    if (ticket_) { ticket_->state_.store(AssetLoadState::Failed);
        ticket_->diagnostics.finish(core::diagnostics::TaskState::Failed, core::diagnostics::TaskReason::PublicationRejected); }
}

MeshChunkLoadResult MeshChunkLoadJob::run(
    std::shared_ptr<MeshChunkLoadTicket> ticket,
    MeshChunkLoadRequest request) {
    MeshChunkLoadResult result;
    core::diagnostics::TaskExecution diagnostic_execution(ticket->diagnostics);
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
        if (ticket->state() == AssetLoadState::ReadyToCommit) ticket->diagnostics.awaiting_commit();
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
    // The Renderer retains its original two loading/publication slots. At most
    // those two native workers can wait here; no unbounded waiting async launch.
    auto permit=ticket->admission_->wait();
    if(!permit||ticket->cancel_requested_.load()){
        permit.finish();ticket->admission_->release_retained();
        ticket->state_.store(AssetLoadState::Cancelled);result.error="Asset load was cancelled before admission";
        ticket->diagnostics.finish(core::diagnostics::TaskState::Cancelled,core::diagnostics::TaskReason::UserOrLifecycle);return result;
    }
    core::ResourceWorkExecution execution(permit);
    core::diagnostics::TaskExecution diagnostic_execution(ticket->diagnostics);
    result=prepare_model(asset_cache,ticket,std::move(request));
    if(ticket->cancel_requested_.load())ticket->state_.store(AssetLoadState::Cancelled);
    if(ticket->state()!=AssetLoadState::ReadyToCommit){
        // Failed/cancelled results are diagnostics, never a partial model. Drop
        // heavy aliases before returning their reservation, including exceptions.
        ModelAssetLoadResult failure;failure.error=std::move(result.error);failure.statistics=result.statistics;
        failure.request_identity=std::move(result.request_identity);failure.registry_generation=result.registry_generation;
        failure.queue_wait_milliseconds=result.queue_wait_milliseconds;result=std::move(failure);
        ticket->retained_payload_bytes_.store(0);ticket->ready_nanoseconds_.store(0);
        permit.finish();ticket->admission_->release_retained();
    }
    return result;
}

ModelAssetLoadResult AssetLoadJob::prepare_model(CpuAssetCache* asset_cache,
    std::shared_ptr<AssetLoadTicket> ticket,ModelAssetLoadRequest request) {
    ModelAssetLoadResult result;
    const auto load_started = std::chrono::steady_clock::now();
    result.queue_wait_milliseconds = std::chrono::duration<double, std::milli>(load_started - request.queued_at).count();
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
                    model_snapshot, container,
                    &container_statistics, &result.error)) {
                ticket->state_.store(AssetLoadState::Failed);
                return result;
            }
            if (!request.generated_prefab_uuid.empty()) {
                if (container.index.prefab.uuid != request.generated_prefab_uuid) {
                    result.error = "Model Artifact no longer contains the requested Prefab";
                    ticket->state_.store(AssetLoadState::Failed);
                    return result;
                }
                for (std::size_t i = 0; i < container.index.meshes.size(); ++i)
                    result.embedded_slots.emplace(container.index.meshes[i].mesh_ref.uuid,
                        container.index.prefab.mesh_slots[i]);
            }
            ticket->progress_.store(0.12f);
            if (cancelled()) return result;
            const auto model_decode_started = std::chrono::steady_clock::now();
            if (!unpack_model_container_model(
                    container, result.model, &result.error)) {
                ticket->state_.store(AssetLoadState::Failed);
                return result;
            }
            ticket->progress_.store(0.18f);
            result.statistics.model_deserialize_milliseconds += std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - model_decode_started).count();
            if (cancelled()) return result;
            const auto mesh_decode_started = std::chrono::steady_clock::now();
            if (!unpack_model_container_meshes(
                    container, result.meshes, &result.error, &result.statistics)) {
                ticket->state_.store(AssetLoadState::Failed);
                return result;
            }
            if (std::ranges::any_of(container.index.meshes, &ModelContainerMeshEntry::skinned)) {
                if (request.generated_prefab_uuid.empty()) {
                    for (auto& mesh : result.meshes) mesh->skin_enabled = false;
                    result.warnings.push_back("Legacy ModelComponent uses the imported bind shape for a rigged model");
                } else {
                    const auto path = request.artifact_paths.find(container.index.skeleton_ref.uuid);
                    auto skeleton = std::make_shared<SkeletonAsset>();
                    if (path == request.artifact_paths.end() ||
                        !ModelArtifactReader::read(path->second, *skeleton, &result.error) ||
                        !validate_skeleton_container(*skeleton, container.index, &result.error)) {
                        if (result.error.empty()) result.error = "Missing Skeleton Artifact";
                        ticket->state_.store(AssetLoadState::Failed);
                        return result;
                    }
                    for (const auto& skin : skeleton->meshes) {
                        const auto mesh = std::ranges::find_if(result.meshes, [&](const auto& mesh) { return mesh->handle == skin.mesh; });
                        if (mesh == result.meshes.end() || !valid_skin_weights((*mesh)->geometry.vertices, skin.joints.size())) {
                            result.error = "Skinned mesh weights or palette indices are invalid";
                            ticket->state_.store(AssetLoadState::Failed);
                            return result;
                        }
                    }
                    result.skeleton = std::move(skeleton);
                    std::size_t animation_keys = 0;
                    for (const auto& ref : container.index.animation_refs) {
                        if (cancelled()) return result;
                        const auto path = request.artifact_paths.find(ref.uuid);
                        auto clip = std::make_shared<AnimationAsset>();
                        std::string error;
                        if (path == request.artifact_paths.end() ||
                            !ModelArtifactReader::read(path->second, *clip, &error) ||
                            clip->handle != ref || !validate_animation_container(*clip, *result.skeleton, container.index) ||
                            clip->key_count() > kModelAnimationKeyLimit - animation_keys) {
                            result.warnings.push_back("Animation Clip " + ref.uuid + " unavailable: " +
                                (error.empty() ? "missing, invalid joint binding or animation budget exceeded" : error));
                            continue;
                        }
                        animation_keys += clip->key_count();
                        result.retained_payload_bytes += sizeof(AnimationAsset) + clip->key_count() *
                            std::max(sizeof(AnimationKey<glm::vec3>), sizeof(AnimationKey<glm::quat>));
                        result.animations.push_back(std::move(clip));
                    }
                }
            }
            ticket->progress_.store(0.24f);
            result.statistics.mesh_deserialize_milliseconds += std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - mesh_decode_started).count();
            if (cancelled()) return result;
            result.statistics.file_open_count +=
                identity_metrics.file_open_count +
                container_statistics.file.file_open_count;
            result.statistics.metadata_parse_milliseconds += container_statistics.metadata_parse_milliseconds;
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
            result.statistics.cache_lock_wait_milliseconds += identity_metrics.lock_wait_milliseconds +
                container_statistics.file.lock_wait_milliseconds;
            result.statistics.peak_read_buffer_bytes = model_snapshot.file_size;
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
                model_snapshot,
                AssetType::Model,
                result.model_key,
                &result.error)) {
            if (result.error.empty())
                result.error = "Loaded Model UUID does not match request";
            ticket->state_.store(AssetLoadState::Failed);
            return result;
        }
        result.cache_hit = is_container ? false : model_hit;
        // Decoded meshes own their final CPU streams. Do not retain a second
        // whole-file owner throughout material/texture decoding and commit.
        container = {};
        model_snapshot.bytes.reset();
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
            auto dependency_started = std::chrono::steady_clock::now();
            double dependency_children = result.statistics.file_read_milliseconds + result.statistics.metadata_parse_milliseconds;
            if (!ModelArtifactReader::read(
                    path->second, *material, &result.error, &result.statistics)) {
                ticket->state_.store(AssetLoadState::Failed);
                return result;
            }
            result.source_materials.emplace(material_ref.uuid,*material);
            bool overridden = false;
            if (const auto remap = result.model->material_remaps.find(material_ref.uuid);
                remap != result.model->material_remaps.end()) {
                if (const auto custom = request.user_materials.find(remap->second);
                    custom != request.user_materials.end()) {
                    *material = custom->second;
                    overridden = true;
                } else if (const auto custom_path = request.user_material_paths.find(remap->second);
                    custom_path != request.user_material_paths.end()) {
                    ::MaterialAsset user;
                    std::string diagnostic;
                    if (MaterialAssetSerializer::load(custom_path->second, user, &diagnostic) && user.handle.uuid == remap->second) {
                        *material = material_surface_data(user, true);
                        if (!user.material.texture_slot.empty())
                            result.warnings.push_back("Custom .mat legacy texture_slot is not a model texture binding; using scalar values: " + remap->second);
                        overridden = true;
                    } else result.warnings.push_back("Cannot load material override UUID " + remap->second + ": " + diagnostic);
                } else if (const auto replacement = request.artifact_paths.find(remap->second);
                    replacement != request.artifact_paths.end()) {
                    MaterialAsset replacement_material;
                    std::string diagnostic;
                    if (ModelArtifactReader::read(replacement->second, replacement_material, &diagnostic, &result.statistics) &&
                        replacement_material.handle.uuid == remap->second) {
                        *material = std::move(replacement_material);
                        overridden = true;
                    } else {
                        result.warnings.push_back("Cannot load material override UUID " + remap->second + ": " + diagnostic);
                    }
                } else {
                    result.warnings.push_back("Missing material override UUID: " + remap->second);
                }
                if(!overridden) {
                    *material=material_surface_data(make_missing_material_asset(),true);
                    overridden=true; // missing override must not silently show the source material
                }
                material->handle = material_ref; // the draw slot keeps its source identity
            }
            if (!overridden && !result.model->use_imported_materials) {
                const bool double_sided = material->double_sided;
                *material = MaterialAsset{};
                material->handle = material_ref;
                material->name = "Default display material";
                material->double_sided = double_sided;
            }
            result.statistics.dependency_decode_verify_milliseconds += std::max(0.0,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - dependency_started).count() -
                (result.statistics.file_read_milliseconds + result.statistics.metadata_parse_milliseconds - dependency_children));
            for (const auto& binding : material->textures) {
                if (!loaded_textures.insert(
                        binding.texture_ref.uuid).second) continue;
                const auto texture_path =
                    request.artifact_paths.find(binding.texture_ref.uuid);
                if (texture_path == request.artifact_paths.end()) continue;
                auto texture = std::make_shared<TextureAsset>();
                dependency_started = std::chrono::steady_clock::now();
                dependency_children = result.statistics.file_read_milliseconds + result.statistics.metadata_parse_milliseconds;
                if (!ModelArtifactReader::read(
                        texture_path->second, *texture, &result.error, &result.statistics)) {
                    ticket->state_.store(AssetLoadState::Failed);
                    return result;
                }
                result.statistics.dependency_decode_verify_milliseconds += std::max(0.0,
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - dependency_started).count() -
                    (result.statistics.file_read_milliseconds + result.statistics.metadata_parse_milliseconds - dependency_children));
                result.textures.push_back(std::move(texture));
            }
            result.materials.push_back(std::move(material));
            ++completed_dependencies;
            ticket->progress_.store(
                0.25f + 0.55f * completed_dependencies / dependency_count);
        }
        if (cancelled()) return result;
        for (size_t index = 0; index < result.meshes.size(); ++index) {
            const auto& mesh = result.meshes[index];
            if (!mesh || !result.mesh_lookup.emplace(mesh->handle.uuid, index).second) {
                result.error = "Duplicate or missing Mesh in upload publication plan";
                ticket->state_.store(AssetLoadState::Failed);
                return result;
            }
            result.vertex_count += mesh->geometry.vertices.positions.size();
            result.retained_payload_bytes += CpuAssetCache::payload_bytes(*mesh);
            result.index_count += mesh->geometry.indices.size();
            result.chunk_count += static_cast<uint32_t>(mesh->chunks.size());
            for (const auto& chunk : mesh->chunks) {
                result.lod_count += static_cast<uint32_t>(chunk.lods.size());
                for (const auto& lod : chunk.lods)
                    result.meshlet_count += static_cast<uint32_t>(lod.meshlets.size());
            }
        }
        result.statistics.cpu_load_total_milliseconds =
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - load_started).count();
        ticket->progress_.store(0.9f);
        result.retained_payload_bytes+=CpuAssetCache::payload_bytes(*result.model);
        for(const auto& texture:result.textures)if(texture)result.retained_payload_bytes+=texture->data.capacity();
        result.retained_payload_bytes+=result.materials.capacity()*sizeof(std::shared_ptr<MaterialAsset>);
        result.ready_at = std::chrono::steady_clock::now();
        ticket->retained_payload_bytes_.store(result.retained_payload_bytes);
        ticket->ready_nanoseconds_.store(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(result.ready_at.time_since_epoch()).count()));
        AssetLoadState expected=AssetLoadState::Loading;
        if(cancelled()||!ticket->state_.compare_exchange_strong(expected,AssetLoadState::ReadyToCommit)){
            result.error="Asset load cancelled before result publication";return result;
        }
        ticket->diagnostics.awaiting_commit(result.retained_payload_bytes,result.retained_payload_bytes);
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

} // namespace sentwin::assets
