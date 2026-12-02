#pragma once
#include "AssetPreviewService.h"
#include <functional>
#include <map>

namespace sentwin::editor::preview {
// Renderer-owned resources. Upload closures own tickets, never a Scene or service address.
struct PreviewGpuUpload {
    std::shared_ptr<void> resource;
    std::function<bool()> complete, failed;
    // Shared queue ticket owns its Timeline target or Fence-backed batch status.
    std::shared_ptr<void> ticket_owner;
    std::function<uint64_t()> timeline_value;
};
struct PreviewGpuBackend {
    std::function<PreviewGpuUpload(AssetPreviewCpuResult, std::string&)> upload;
    std::function<uint64_t(const std::shared_ptr<void>&)> bind;
    std::function<void(uint64_t)> unbind;
    std::function<void(const AssetPreviewKey&,uint64_t,size_t,uint64_t,std::string_view,std::string_view)> report;
};
class TexturePreviewGpuBridge {
public:
    explicit TexturePreviewGpuBridge(PreviewGpuBackend backend) : backend_(std::move(backend)) {}
    void enqueue(AssetPreviewCpuResult result, uint64_t project_token);
    void pump(AssetPreviewService* current_service, uint64_t project_token, uint64_t completed_frame);
    uint64_t resolve(AssetPreviewHandle handle, uint64_t current_frame);
    // Only after the renderer's existing upload drain and graphics completion.
    void shutdown_after_gpu_idle();
private:
    struct Pending { AssetPreviewKey key; uint64_t generation, token; size_t bytes; PreviewGpuUpload upload; std::string error; AssetPreviewGpuPublication publication; };
    struct Entry { AssetPreviewHandle handle; std::shared_ptr<void> resource; uint64_t descriptor, token, last_used=0; bool retired=false; };
    PreviewGpuBackend backend_;
    std::vector<Pending> pending_;
    std::map<uint64_t,Entry> entries_;
    uint64_t next_id_=1;
    uint64_t next_ticket_id_=1;
};
}
