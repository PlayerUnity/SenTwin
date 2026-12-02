#pragma once

#include "../../../VulkanCommon.h"

#include <cstdint>
#include <string>

namespace sentwin::rhi::vulkan::preview {

enum class PreviewRenderStatus : std::uint8_t {
    Success,
    NoChange,
    InvalidSize,
    InvalidBounds,
    UnsupportedDevice,
    PipelineUnavailable,
    ResourceNotResident,
    CreationFailed,
    BudgetExceeded,
    NotInitialized,
    RequestTooLarge,
};

struct PreviewRenderResult {
    PreviewRenderStatus status = PreviewRenderStatus::Success;
    std::string diagnostic;
    bool success() const noexcept {
        return status == PreviewRenderStatus::Success ||
            status == PreviewRenderStatus::NoChange;
    }
};

struct PreviewRenderTarget {
    VkImage color_image = VK_NULL_HANDLE;
    VkDeviceMemory color_memory = VK_NULL_HANDLE;
    VkImageView color_view = VK_NULL_HANDLE;
    VkImage depth_image = VK_NULL_HANDLE;
    VkDeviceMemory depth_memory = VK_NULL_HANDLE;
    VkImageView depth_view = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    VkRenderPass render_pass = VK_NULL_HANDLE;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptor_layout = VK_NULL_HANDLE;
    VkDescriptorPool descriptor_pool = VK_NULL_HANDLE;
    VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
    VkDescriptorImageInfo descriptor{};
    VkFormat color_format = VK_FORMAT_UNDEFINED;
    VkFormat depth_format = VK_FORMAT_UNDEFINED;
    std::uint32_t size = 0;
    std::uint64_t handle_id = 0;
    std::uint64_t last_use_serial = 0;

    bool valid() const noexcept {
        return color_image && color_view && depth_image && depth_view &&
            sampler && render_pass && framebuffer && descriptor_set && size;
    }
};

class IPreviewRenderTargetBackend {
public:
    virtual ~IPreviewRenderTargetBackend() = default;
    virtual PreviewRenderResult create(VkPhysicalDevice physical_device,
        VkDevice device, std::uint32_t size,
        PreviewRenderTarget& output) = 0;
    virtual void destroy(VkDevice device, PreviewRenderTarget& target) = 0;
    virtual PreviewRenderResult create_hdr(VkPhysicalDevice, VkDevice, std::uint32_t, PreviewRenderTarget&) {
        return {PreviewRenderStatus::UnsupportedDevice,"Preview backend has no floating-point target support."};
    }
};

std::uint32_t normalize_preview_size(std::uint32_t requested) noexcept;

} // namespace sentwin::rhi::vulkan::preview
