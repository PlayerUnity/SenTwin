#pragma once

#include "VulkanCommon.h"
#include "VulkanContext.h"

class VulkanSwapchain {
public:
    void init(VulkanContext* context, GLFWwindow* window);
    void cleanup();
    void recreate();

    VkSwapchainKHR swapchain() const { return swapchain_; }
    VkFormat image_format() const { return image_format_; }
    VkExtent2D extent() const { return extent_; }
    VkRenderPass render_pass() const { return render_pass_; }
    const std::vector<VkFramebuffer>& framebuffers() const { return framebuffers_; }

private:
    VkSurfaceFormatKHR choose_surface_format(
        const std::vector<VkSurfaceFormatKHR>& available_formats) const;
    VkPresentModeKHR choose_present_mode(
        const std::vector<VkPresentModeKHR>& available_present_modes) const;
    VkExtent2D choose_extent(const VkSurfaceCapabilitiesKHR& capabilities) const;

    void create_swapchain();
    void create_image_views();
    void create_render_pass();
    void create_depth_resources();
    void create_framebuffers();
    VkFormat find_depth_format() const;
    VkFormat find_supported_format(
        const std::vector<VkFormat>& candidates,
        VkImageTiling tiling,
        VkFormatFeatureFlags features) const;
    uint32_t find_memory_type(uint32_t type_filter, VkMemoryPropertyFlags properties) const;
    void create_image(
        uint32_t width,
        uint32_t height,
        VkFormat format,
        VkImageTiling tiling,
        VkImageUsageFlags usage,
        VkMemoryPropertyFlags properties,
        VkImage& image,
        VkDeviceMemory& image_memory);
    VkImageView create_image_view(
        VkImage image,
        VkFormat format,
        VkImageAspectFlags aspect_flags) const;

private:
    VulkanContext* context_ = nullptr;
    GLFWwindow* window_ = nullptr;

    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    std::vector<VkImage> images_;
    std::vector<VkImageView> image_views_;
    VkFormat image_format_ = VK_FORMAT_UNDEFINED;
    VkExtent2D extent_{};

    VkRenderPass render_pass_ = VK_NULL_HANDLE;
    VkImage depth_image_ = VK_NULL_HANDLE;
    VkDeviceMemory depth_image_memory_ = VK_NULL_HANDLE;
    VkImageView depth_image_view_ = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> framebuffers_;
};
