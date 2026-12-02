#include "AssetPreviewApplicationSession.h"

namespace sentwin::editor::preview {

AssetPreviewApplicationSession::~AssetPreviewApplicationSession() { close(); }

void AssetPreviewApplicationSession::open(std::string uuid, std::uint64_t token,
    std::shared_ptr<AssetPreviewRegistry> registry,
    AssetPreviewServiceConfig config) {
    close();
    if (uuid.empty()) return;
    project_uuid_ = std::move(uuid);
    token_ = token;
    frame_count_ = 0;
    registry_ = std::move(registry);
    if (!registry_) registry_ = std::make_shared<AssetPreviewRegistry>();
    service_ = std::make_unique<AssetPreviewService>(registry_, config);
    service_->activate_project(project_uuid_, token_);
}

void AssetPreviewApplicationSession::close() {
    if (service_) {
        service_->begin_project_close(project_uuid_);
        // shutdown cancels queued work and joins active workers. No provider
        // can run after the enclosing project's CPU systems are destroyed.
        service_->shutdown();
        service_.reset();
    }
    project_uuid_.clear();
    registry_.reset();
    token_ = 0;
}

void AssetPreviewApplicationSession::begin_frame(const GpuConsumer& consumer, std::optional<AssetPreviewType> type) {
    if (!service_) return;
    ++frame_count_;
    service_->begin_frame();
    service_->pump_cpu_completions();
    // With no renderer consumer installed, retain bounded ReadyForGpu results.
    // Dequeuing would incorrectly strand them in Rendering forever.
    if (consumer) {
        if(type) {
            for(auto& result:service_->take_ready_for_gpu(64,type)) consumer(std::move(result));
        } else {
            // RGBA uploads and independent Model offscreen render requests.
            for(auto& result:service_->take_ready_for_gpu(64)) consumer(std::move(result));
        }
    }
}

AssetPreviewQueryResult AssetPreviewApplicationSession::query(
    AssetPreviewRequest request) {
    if (service_ && (request.key.project_uuid != project_uuid_ ||
            request.project_lifecycle_operation_token != token_))
        return service_->query_or_schedule(std::move(request));
    if (service_ && registry_->has_provider(request.asset_type))
        return service_->query_or_schedule(std::move(request));
    AssetPreviewQueryResult result;
    result.state = service_ ? AssetPreviewState::Failed : AssetPreviewState::Cancelled;
    result.error = {service_ ? AssetPreviewErrorType::UnsupportedType :
            AssetPreviewErrorType::Cancelled,
        service_ ? "No preview provider is registered for this asset type." :
            "Project preview service is inactive.", request.key.asset_uuid,
        service_ ? "Texture provider is not implemented; no synthetic Ready result is published." :
            "Project is not Loaded or is Closing."};
    return result;
}

void AssetPreviewApplicationSession::replace_registry(
    std::shared_ptr<AssetPreviewRegistry> registry) {
    if (!service_ || !registry) return;
    registry_ = std::move(registry);
    service_->replace_registry(registry_);
}

} // namespace sentwin::editor::preview
