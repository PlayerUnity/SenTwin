#include "VulkanAssetPreviewRenderer.h"
#include "../../../editor/preview/AssetPreviewService.h"

namespace sentwin::rhi::vulkan::preview {
PreviewRenderResult VulkanAssetPreviewRenderer::publish_completed_output(
    editor::preview::AssetPreviewService& service,const editor::preview::AssetPreviewKey& key,
    uint64_t generation,editor::preview::AssetPreviewHandle handle,uint64_t completed) {
    PreviewGpuOutput output;
    auto ready=completed_output(handle,completed,output);
    if(!ready.success())return ready;
    const auto session=submission_sessions_.find(handle.id);
    if(session==submission_sessions_.end() || session->second!=service.gpu_session_id()) {
        retire(handle,completed);
        return {PreviewRenderStatus::ResourceNotResident,"Expired preview service session; output not published."};
    }
    if(service.ready_handle_current(key,generation,handle))return {PreviewRenderStatus::NoChange,"Already published."};
    if((key.preview_type!=editor::preview::AssetPreviewType::Model && key.preview_type!=editor::preview::AssetPreviewType::Material) ||
        !service.gpu_request_current(key,generation)) {
        retire(handle,completed);
        return {PreviewRenderStatus::ResourceNotResident,"Expired Project/Asset/Request Generation; output not published."};
    }
    editor::preview::AssetPreviewGpuPublication publication;
    publication.width=publication.height=output.size;publication.upload_complete=true;
    publication.timeline_target=completed;
    if(!service.publish_ready(key,generation,handle,size_t(output.size)*output.size*8,publication)) {
        retire(handle,completed);
        return {PreviewRenderStatus::ResourceNotResident,"Preview publication rejected; output retired."};
    }
    return {};
}
}
