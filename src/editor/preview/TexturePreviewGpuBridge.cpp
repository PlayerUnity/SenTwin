#include "TexturePreviewGpuBridge.h"
#include <algorithm>
namespace sentwin::editor::preview {
void TexturePreviewGpuBridge::enqueue(AssetPreviewCpuResult result, uint64_t token) {
    // Never upload or publish failed/cancelled/stale CPU results, even if a caller
    // accidentally forwards them instead of consuming the service's GPU queue.
    if(result.state!=AssetPreviewState::ReadyForGpu) return;
    if(result.key.preview_type!=AssetPreviewType::Texture && result.key.preview_type!=AssetPreviewType::Material) return;
    auto key=result.key; auto generation=result.request_generation; auto bytes=result.rgba8_pixels.size();
    std::string error;
    AssetPreviewGpuPublication publication;
    publication.width=result.width;publication.height=result.height;publication.ticket_id=next_ticket_id_++;
    PreviewGpuUpload upload;
    try { upload=backend_.upload(std::move(result),error); }
    catch(const std::exception& exception) {error=exception.what();}
    catch(...) {error="Unknown preview upload exception.";}
    pending_.push_back({std::move(key),generation,token,bytes,std::move(upload),std::move(error),publication});
    if(backend_.report) {
        const auto& pending=pending_.back();
        backend_.report(pending.key,pending.generation,pending.bytes,
            pending.upload.timeline_value?pending.upload.timeline_value():0,"Submitted",pending.error);
    }
}
void TexturePreviewGpuBridge::pump(AssetPreviewService* service,uint64_t token,uint64_t completed) {
    if(service) for(auto handle:service->take_retired_gpu_handles(false)) {
        auto entry=entries_.find(handle.id);
        if(entry!=entries_.end() && entry->second.handle==handle) entry->second.retired=true;
    }
    // A different session must not inherit bindings, even when its project UUID is identical.
    for(auto it=pending_.begin();it!=pending_.end();) {
        const bool failed=!it->upload.resource || !it->upload.complete || !it->upload.failed || it->upload.failed();
        if(it->upload.resource && it->upload.complete && !it->upload.complete()) {
            if(service && it->token==token)service->wait_gpu_request(it->key,it->generation,false);
            ++it;continue;
        }
        const bool valid=service && it->token==token && service->gpu_request_current(it->key,it->generation);
        bool published=false;
        if(valid && !failed) {
            uint64_t descriptor=0;
            try {descriptor=backend_.bind(it->upload.resource);} catch(...) {}
            if(descriptor) {
                AssetPreviewHandle handle{next_id_++,it->generation};
                entries_.emplace(handle.id,Entry{handle,it->upload.resource,descriptor,token});
                it->publication.upload_complete=true;
                it->publication.timeline_target=it->upload.timeline_value?it->upload.timeline_value():0;
                published=service->publish_ready(it->key,it->generation,handle,it->bytes,it->publication);
                if(!published) entries_.at(handle.id).retired=true;
            } else { it->error="Preview descriptor allocation failed."; service->fail_gpu_request(it->key,it->generation,
                {AssetPreviewErrorType::InternalError,"Texture preview GPU binding failed.",it->key.asset_uuid,"Preview descriptor allocation failed."});
            }
        } else if(valid) service->fail_gpu_request(it->key,it->generation,
            {AssetPreviewErrorType::InternalError,"Texture preview upload failed.",it->key.asset_uuid,
                it->error.empty()?"Shared upload queue failed the preview upload.":it->error});
        if(backend_.report) backend_.report(it->key,it->generation,it->bytes,
            it->upload.timeline_value?it->upload.timeline_value():0,
            !valid?"Expired":published?"Published":"Failed",it->error);
        // Submitted stale uploads retain ownership until their shared ticket completes.
        if(service && it->token==token)service->finish_gpu_request(it->key,it->generation);
        it=pending_.erase(it);
    }
    if(service) for(auto handle:service->take_retired_gpu_handles(false)) {
        auto found=entries_.find(handle.id);
        if(found!=entries_.end() && found->second.handle==handle) found->second.retired=true;
    }
    std::size_t released=0;
    for(auto it=entries_.begin();it!=entries_.end();) {
        if(!service || it->second.token!=token) it->second.retired=true;
        if(it->second.retired && it->second.last_used<=completed && released<32) {
            backend_.unbind(it->second.descriptor);it=entries_.erase(it);
            ++released;
        } else ++it;
    }
}
uint64_t TexturePreviewGpuBridge::resolve(AssetPreviewHandle handle,uint64_t frame) {
    auto found=entries_.find(handle.id);
    if(found==entries_.end() || found->second.handle!=handle || found->second.retired) return 0;
    found->second.last_used=std::max(frame,found->second.last_used);
    return found->second.descriptor;
}
void TexturePreviewGpuBridge::shutdown_after_gpu_idle() {
    pending_.clear();
    for(auto& [id,entry]:entries_) backend_.unbind(entry.descriptor);
    entries_.clear();
}
}
