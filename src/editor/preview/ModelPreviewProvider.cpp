#include "ModelPreviewProvider.h"

#include <chrono>
#include <unordered_set>
#include <cmath>
#include <limits>

namespace sentwin::editor::preview {


bool validate_model_preview_payload(const ModelPreviewPayload& payload,std::string& error,const std::atomic<bool>* cancelled) {
    const auto fail=[&](const char* text){error=text;return false;};
    if(cancelled && cancelled->load())return fail("Preview cancelled");
    if(!payload.bounds.valid() || !payload.complete_outline || !payload.chunk_count ||
        payload.draws.size()!=payload.chunk_count) return fail("Incomplete model/chunk coverage or invalid Bounds.");
    std::unordered_set<std::string> keys,meshes;
    for(const auto& draw:payload.draws) {
        if(cancelled && cancelled->load())return fail("Preview cancelled");
        if(draw.mesh_uuid.empty() || draw.chunk_index>=payload.chunk_count || !keys.insert(draw.mesh_uuid+":"+std::to_string(draw.chunk_index)).second)
            return fail("Empty mesh identity or duplicate chunk/LOD.");
        meshes.insert(draw.mesh_uuid);
        if(draw.vertices.empty() || draw.indices.empty() || draw.indices.size()%3 ||
            draw.vertices.size()>std::numeric_limits<uint32_t>::max() || draw.indices.size()>std::numeric_limits<uint32_t>::max())
            return fail("Invalid triangle/vertex Range.");
        size_t checkpoint=0;
        for(auto index:draw.indices) {
            if((checkpoint++%4096)==0 && cancelled && cancelled->load())return fail("Preview cancelled");
            if(index>=draw.vertices.size())return fail("Index outside vertex Range.");
        }
        for(const auto& vertex:draw.vertices) {
            if((checkpoint++%4096)==0 && cancelled && cancelled->load())return fail("Preview cancelled");
            for(int axis=0;axis<3;++axis)
                if(!std::isfinite(vertex.position[axis]) || !std::isfinite(vertex.normal[axis]))
                    return fail("Non-finite vertex data.");
        }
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
    const auto cancelled=[&] {
        if(!request.preparation_cancelled || !request.preparation_cancelled->load())return false;
        result.state=AssetPreviewState::Cancelled;
        result.error={AssetPreviewErrorType::Cancelled,"Preview preparation cancelled.",request.key.asset_uuid,"Cancelled at a safe CPU stage boundary."};return true;
    };
    if(cancelled())return result;
    if (!source_ || request.asset_type != assets::AssetType::Model) {
        result.state = AssetPreviewState::Failed;
        result.error = {AssetPreviewErrorType::InvalidRequest,
            "Model preview request is invalid.", request.key.asset_uuid,
            "Missing Model preview source or incorrect AssetType."};
        return result;
    }
    const auto header_started = std::chrono::steady_clock::now();
    std::string error;
    auto index = source_->read_index(request.key.asset_uuid, error,request.preparation_limits);
    if(cancelled())return result;
    const double header_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - header_started).count();
    if (!index || index->model_uuid != request.key.asset_uuid ||
        !index->bounds.valid()) {
        result.state = AssetPreviewState::Failed;
        result.error = {error.starts_with("PreviewBudget:")?AssetPreviewErrorType::BudgetExceeded:AssetPreviewErrorType::ArtifactMissing,
            "Model preview metadata is unavailable.", request.key.asset_uuid,
            error.empty() ? "Invalid Model index or bounds." : std::move(error)};
        return result;
    }
    if(index->chunk_count>request.preparation_limits.draw_items || index->minimum_geometry_bytes>request.preparation_limits.geometry_bytes ||
        uint64_t(index->chunk_count)*sizeof(ModelPreviewDrawItem)>request.preparation_limits.result_bytes) {
        result.state=AssetPreviewState::Failed;result.error={AssetPreviewErrorType::BudgetExceeded,
            "Model preview exceeds indexed geometry/draw admission budget.",request.key.asset_uuid,"Rejected before vertex/index preparation."};return result;
    }
    const auto lod_started = std::chrono::steady_clock::now();
    auto loaded = source_->read_lowest_complete_lod(*index,request.preparation_limits);
    if(cancelled() || loaded.status==ModelPreviewLoadStatus::Cancelled) {result.state=AssetPreviewState::Cancelled;return result;}
    const double lod_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - lod_started).count();
    if (loaded.status == ModelPreviewLoadStatus::Loading) {
        result.state = AssetPreviewState::Waiting;
        result.error = {AssetPreviewErrorType::ResourcePending,
            "Model preview data is still loading.", request.key.asset_uuid,
            std::move(loaded.diagnostic)};
        return result;
    }
    if (loaded.status != ModelPreviewLoadStatus::Ready || !loaded.payload) {
        result.state = AssetPreviewState::Failed;
        const auto type = loaded.status==ModelPreviewLoadStatus::BudgetExceeded?AssetPreviewErrorType::BudgetExceeded:loaded.status == ModelPreviewLoadStatus::Missing ||
                loaded.status == ModelPreviewLoadStatus::Deleted
            ? AssetPreviewErrorType::AssetMissing
            : AssetPreviewErrorType::DecodeFailed;
        result.error = {type, "Model preview could not be prepared.",
            request.key.asset_uuid, std::move(loaded.diagnostic)};
        return result;
    }
    // Freeze before validating. A source may share a CPU cache value: never
    // stamp a certificate on a mutable alias owned by another consumer.
    auto owned=loaded.payload.use_count()==1?
        std::make_shared<ModelPreviewPayload>(std::move(*loaded.payload)):
        std::make_shared<ModelPreviewPayload>(*loaded.payload);
    auto& payload = *owned;
    const auto sizes=model_preview_sizes(payload);
    const auto certificate_bytes=sizeof(PreparedModelPreviewPayload)-sizeof(ModelPreviewPayload)+request.key.project_uuid.capacity()+request.key.asset_uuid.capacity()+2;
    if(!sizes.valid || sizes.geometry_bytes>request.preparation_limits.geometry_bytes || certificate_bytes>request.preparation_limits.result_bytes ||
        sizes.retained_bytes>request.preparation_limits.result_bytes-certificate_bytes ||
        payload.draws.size()>request.preparation_limits.draw_items) {
        result.state=AssetPreviewState::Failed;result.error={AssetPreviewErrorType::BudgetExceeded,
            "Model preview exceeds actual geometry or CPU cache budget.",request.key.asset_uuid,"No automatic reprepare until invalidation."};return result;
    }
    payload.bounds = index->bounds;
    payload.model_preview_header_ms = header_ms;
    payload.low_lod_read_ms = lod_ms;
    payload.node_count = index->node_count;
    payload.mesh_count = index->mesh_count;
    payload.material_count =
        static_cast<std::uint32_t>(index->material_uuids.size());
    payload.chunk_count = index->chunk_count;
    payload.preview_bytes = sizes.geometry_bytes;
    if(request.preparation_cancelled && request.preparation_cancelled->load()) {
        result.state=AssetPreviewState::Cancelled;return result;
    }
    ++result.full_geometry_validations;
    const auto validation_started=std::chrono::steady_clock::now();
    const bool valid=validate_model_preview_payload(payload,error,request.preparation_cancelled.get());
    result.validation_elapsed_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-validation_started).count();
    if(!valid) {
        if(cancelled())return result;
        result.state=AssetPreviewState::Failed;
        result.error={AssetPreviewErrorType::DecodeFailed,"Invalid model preview draw data.",request.key.asset_uuid,error};
        return result;
    }
    if(cancelled())return result;
    result.render_payload = std::shared_ptr<const PreparedModelPreviewPayload>(new PreparedModelPreviewPayload(
        std::move(payload),request.key,request.request_generation));
    result.state = AssetPreviewState::ReadyForGpu;
    return result;
}

} // namespace sentwin::editor::preview
