#pragma once

#include "AssetPreviewService.h"
#include <functional>

namespace nexus::editor::preview {

// Project-owned application glue. It owns no ProjectContext, Scene or Vulkan
// pointers. Closing joins CPU work before the editor releases project systems.
class AssetPreviewApplicationSession {
public:
    using GpuConsumer = std::function<void(AssetPreviewCpuResult)>;
    ~AssetPreviewApplicationSession();
    void open(std::string project_uuid, std::uint64_t token,
        std::shared_ptr<AssetPreviewRegistry> registry,
        AssetPreviewServiceConfig config = {});
    void close();
    void begin_frame(const GpuConsumer& gpu_consumer = {}, std::optional<AssetPreviewType> type = {});
    void replace_registry(std::shared_ptr<AssetPreviewRegistry> registry);
    AssetPreviewQueryResult query(AssetPreviewRequest request);
    AssetPreviewService* service() const noexcept { return service_.get(); }
    const std::string& project_uuid() const noexcept { return project_uuid_; }
    std::uint64_t token() const noexcept { return token_; }
    std::uint64_t frame_count() const noexcept { return frame_count_; }
private:
    std::unique_ptr<AssetPreviewService> service_;
    std::shared_ptr<AssetPreviewRegistry> registry_;
    std::string project_uuid_;
    std::uint64_t token_ = 0;
    std::uint64_t frame_count_ = 0;
};

} // namespace nexus::editor::preview
