#include "ModelPreviewProvider.h"

#include <chrono>
#include <unordered_set>
#include <cmath>
#include <limits>

namespace nexus::editor::preview {

bool validate_model_preview_payload(const ModelPreviewPayload& payload,std::string& error) {
    const auto fail=[&](const char* text){error=text;return false;};
    if(!payload.bounds.valid() || !payload.complete_outline || !payload.chunk_count ||
        payload.draws.size()!=payload.chunk_count) return fail("Incomplete model/chunk coverage or invalid Bounds.");
    std::unordered_set<std::string> keys,meshes;
    for(const auto& draw:payload.draws) {
        if(draw.mesh_uuid.empty() || draw.chunk_index>=payload.chunk_count || !keys.insert(draw.mesh_uuid+":"+std::to_string(draw.chunk_index)).second)
            return fail("Empty mesh identity or duplicate chunk/LOD.");
        meshes.insert(draw.mesh_uuid);
        if(draw.vertices.empty() || draw.indices.empty() || draw.indices.size()%3 ||
            draw.vertices.size()>std::numeric_limits<uint32_t>::max() || draw.indices.size()>std::numeric_limits<uint32_t>::max())
            return fail("Invalid triangle/vertex Range.");
        for(auto index:draw.indices) if(index>=draw.vertices.size()) return fail("Index outside vertex Range.");
        for(const auto& vertex:draw.vertices)
            for(int axis=0;axis<3;++axis)
                if(!std::isfinite(vertex.position[axis]) || !std::isfinite(vertex.normal[axis]))
                    return fail("Non-finite vertex data.");
        for(int column=0;column<4;++column) for(int row=0;row<4;++row)
            if(!std::isfinite(draw.transform[column][row])) return fail("Non-finite model Transform.");
        if(std::abs(glm::determinant(glm::mat3(draw.transform)))<1e-8f)
            return fail("Singular model Transform.");
        if(!draw.material_missing) {
            for(int channel=0;channel<4;++channel)if(!std::isfinite(draw.base_color[channel]))return fail("Non-finite material factors.");
            if(!std::isfinite(draw.metallic) || !std::isfinite(draw.roughness))return fail("Non-finite material factors.");
        }
    }
    if(payload.mesh_count && meshes.size()!=payload.mesh_count) return fail("Incomplete Mesh coverage.");
    error.clear();return true;
}

ModelPreviewProvider::ModelPreviewProvider(
    std::shared_ptr<IModelPreviewAssetSource> source)
    : source_(std::move(source)) {}

AssetPreviewType ModelPreviewProvider::preview_type() const noexcept {
    return AssetPreviewType::Model;
}

std::string_view ModelPreviewProvider::provider_name() const noexcept {
    return "Lowest Complete LOD Model Preview";
}

AssetPreviewCpuResult ModelPreviewProvider::prepare_cpu(
    const AssetPreviewRequest& request) {
    AssetPreviewCpuResult result;
    result.key = request.key;
    result.request_generation = request.request_generation;
    if (!source_ || request.asset_type != assets::AssetType::Model) {
        result.state = AssetPreviewState::Failed;
        result.error = {AssetPreviewErrorType::InvalidRequest,
            "Model preview request is invalid.", request.key.asset_uuid,
            "Missing Model preview source or incorrect AssetType."};
        return result;
    }
    const auto header_started = std::chrono::steady_clock::now();
    std::string error;
    auto index = source_->read_index(request.key.asset_uuid, error);
    const double header_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - header_started).count();
    if (!index || index->model_uuid != request.key.asset_uuid ||
        !index->bounds.valid()) {
        result.state = AssetPreviewState::Failed;
        result.error = {AssetPreviewErrorType::ArtifactMissing,
            "Model preview metadata is unavailable.", request.key.asset_uuid,
            error.empty() ? "Invalid Model index or bounds." : std::move(error)};
        return result;
    }
    const auto lod_started = std::chrono::steady_clock::now();
    auto loaded = source_->read_lowest_complete_lod(*index);
    const double lod_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - lod_started).count();
    if (loaded.status == ModelPreviewLoadStatus::Loading) {
        result.state = AssetPreviewState::Cancelled;
        result.error = {AssetPreviewErrorType::Cancelled,
            "Model preview data is still loading.", request.key.asset_uuid,
            std::move(loaded.diagnostic)};
        return result;
    }
    if (loaded.status != ModelPreviewLoadStatus::Ready || !loaded.payload) {
        result.state = AssetPreviewState::Failed;
        const auto type = loaded.status == ModelPreviewLoadStatus::Missing ||
                loaded.status == ModelPreviewLoadStatus::Deleted
            ? AssetPreviewErrorType::AssetMissing
            : AssetPreviewErrorType::DecodeFailed;
        result.error = {type, "Model preview could not be prepared.",
            request.key.asset_uuid, std::move(loaded.diagnostic)};
        return result;
    }
    auto& payload = *loaded.payload;
    payload.bounds = index->bounds;
    payload.model_preview_header_ms = header_ms;
    payload.low_lod_read_ms = lod_ms;
    payload.node_count = index->node_count;
    payload.mesh_count = index->mesh_count;
    payload.material_count =
        static_cast<std::uint32_t>(index->material_uuids.size());
    payload.chunk_count = index->chunk_count;
    std::unordered_set<std::string> chunks;
    payload.preview_bytes = 0;
    for (auto& draw : payload.draws) {
        const std::string key = draw.mesh_uuid + ":" +
            std::to_string(draw.chunk_index);
        if (!chunks.insert(key).second) {
            result.state = AssetPreviewState::Failed;
            result.error = {AssetPreviewErrorType::DecodeFailed,
                "Model preview contains duplicate chunks.",
                request.key.asset_uuid, key};
            return result;
        }
        if (draw.vertices.empty() || draw.indices.empty()) {
            result.state = AssetPreviewState::Failed;
            result.error = {AssetPreviewErrorType::DecodeFailed,
                "Model preview outline is incomplete.",
                request.key.asset_uuid, key};
            return result;
        }
        payload.preview_bytes += draw.vertices.size() *
            sizeof(ModelPreviewVertex) + draw.indices.size() *
            sizeof(std::uint32_t);
    }
    if (!payload.complete_outline || payload.draws.empty() ||
        chunks.size() != index->chunk_count) {
        result.state = AssetPreviewState::Failed;
        result.error = {AssetPreviewErrorType::DecodeFailed,
            "Model preview requires complete low-LOD coverage.",
            request.key.asset_uuid,
            "A partial Chunk set was rejected before GPU submission."};
        return result;
    }
    if(!validate_model_preview_payload(payload,error)) {
        result.state=AssetPreviewState::Failed;
        result.error={AssetPreviewErrorType::DecodeFailed,"Invalid model preview draw data.",request.key.asset_uuid,error};
        return result;
    }
    result.render_payload = std::move(loaded.payload);
    result.state = AssetPreviewState::ReadyForGpu;
    return result;
}

} // namespace nexus::editor::preview
