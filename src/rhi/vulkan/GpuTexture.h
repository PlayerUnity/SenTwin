#pragma once

#include "../../assets/texture/TextureAsset.h"
#include "../../VulkanCommon.h"

#include <string>

namespace nexus::rhi::vulkan {

class GpuTexture {
public:
    ~GpuTexture();
    GpuTexture(const GpuTexture&) = delete;
    GpuTexture& operator=(const GpuTexture&) = delete;
    GpuTexture() = default;

    bool upload(
        VkPhysicalDevice physical_device,
        VkDevice device,
        VkCommandPool command_pool,
        VkQueue queue,
        const assets::TextureAsset& texture,
        std::string* error = nullptr);
    void destroy();

    VkImageView image_view() const { return image_view_; }
    VkSampler sampler() const { return sampler_; }
    const AssetHandle& source_handle() const { return source_handle_; }
    bool valid() const { return image_ != VK_NULL_HANDLE; }

private:
    VkDevice device_ = VK_NULL_HANDLE;
    VkImage image_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkImageView image_view_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    AssetHandle source_handle_;
};

} // namespace nexus::rhi::vulkan
