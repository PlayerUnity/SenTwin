#pragma once

#include "../../assets/texture/TextureAsset.h"
#include "../../VulkanCommon.h"
#include "GpuUploadQueue.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sentwin::rhi::vulkan {

VkFormat vulkan_texture_format(assets::PixelFormat format);
inline constexpr float kDefaultMaterialTextureAnisotropy = 8.0f;
std::optional<VkSamplerCreateInfo> default_material_texture_sampler(
    const VkSamplerCreateInfo& authored, assets::TextureDimension dimension,
    float enabled_anisotropy_limit);

struct TextureUploadTicket {
    std::shared_ptr<GpuUploadTicket> gpu_ticket;

    bool complete() const {
        return gpu_ticket && gpu_ticket->complete;
    }
    bool failed() const {
        return !gpu_ticket || gpu_ticket->failed;
    }
    uint64_t timeline_value() const {
        return gpu_ticket ? gpu_ticket->timeline_value : 0;
    }
    const std::string& error() const {
        static const std::string empty;
        return gpu_ticket ? gpu_ticket->error : empty;
    }
};

class GpuTexture {
public:
    ~GpuTexture();
    GpuTexture(const GpuTexture&) = delete;
    GpuTexture& operator=(const GpuTexture&) = delete;
    GpuTexture() = default;

    std::shared_ptr<TextureUploadTicket> enqueue_upload(
        VkPhysicalDevice physical_device,
        VkDevice device,
        GpuUploadQueue& upload_queue,
        const assets::TextureAsset& texture,
        std::string* error = nullptr);
    void destroy();

    VkImageView image_view() const { return image_view_; }
    VkSampler sampler() const { return sampler_; }
    std::optional<VkSamplerCreateInfo> material_sampler_info(float enabled_anisotropy_limit) const {
        return default_material_texture_sampler(sampler_info_, dimension_, enabled_anisotropy_limit);
    }
    assets::PixelFormat format() const { return format_; }
    assets::TextureDimension dimension() const {return dimension_;}
    const AssetHandle& source_handle() const { return source_handle_; }
    bool valid() const { return image_ != VK_NULL_HANDLE; }

private:
    VkDevice device_ = VK_NULL_HANDLE;
    VkImage image_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkImageView image_view_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkSamplerCreateInfo sampler_info_{};
    AssetHandle source_handle_;
    assets::PixelFormat format_ = assets::PixelFormat::Unknown;
    assets::TextureDimension dimension_=assets::TextureDimension::Texture2D;
};

} // namespace sentwin::rhi::vulkan
