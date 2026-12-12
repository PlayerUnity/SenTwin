#pragma once

#include "VulkanCommon.h"
#include "VulkanContext.h"

class VulkanOffscreenRenderTarget {
public:
    void init(VulkanContext* context, uint32_t width, uint32_t height, bool enable_readback = false,
        VkFormat color_format = VK_FORMAT_R8G8B8A8_UNORM,
        VulkanOffscreenRenderTarget* depth_owner = nullptr, bool request_msaa = false);
    static VkFormat supported_hdr_format(VulkanContext* context);
    void cleanup();
    void recreate(uint32_t width, uint32_t height);
    // Caller must have completed all GPU uses (including ImGui texture users).
    void recreate_after_gpu_completion(uint32_t width, uint32_t height);

    VkExtent2D extent() const { return extent_; }
    VkFormat color_format() const { return color_format_; }
    VkRenderPass render_pass() const { return render_pass_; }
    VkRenderPass load_render_pass() const { return load_render_pass_; }
    VkFramebuffer framebuffer() const { return framebuffer_; }
    VkImageView color_image_view() const { return color_image_view_; }
    VkImage color_image() const { return color_image_; }
    VkImage depth_image() const { return depth_image_; }
    VkImageView depth_image_view() const { return depth_image_view_; }
    VkFormat depth_format() const { return depth_format_; }
    VkSampleCountFlagBits sample_count() const { return samples_; }
    VkSampler sampler() const { return sampler_; }

private:
    void create_render_pass();
    void create_color_resources();
    void create_depth_resources();
    void create_multisample_resources();
    void create_multisample_render_passes(const VkSubpassDependency (&dependencies)[2]);
    void create_sampler();
    void create_framebuffer();
    VkFormat find_depth_format() const;

private:
    VulkanContext* context_ = nullptr;
    bool enable_readback_ = false;
    VulkanOffscreenRenderTarget* depth_owner_ = nullptr; // renderer-owned, outlives borrowed framebuffer
    VkExtent2D extent_{};
    VkFormat color_format_ = VK_FORMAT_R8G8B8A8_UNORM;
    VkFormat depth_format_ = VK_FORMAT_UNDEFINED;
    VkSampleCountFlagBits samples_ = VK_SAMPLE_COUNT_1_BIT;

    struct MultisampleImage {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
    };
    MultisampleImage msaa_color_;
    MultisampleImage msaa_depth_;

    VkRenderPass render_pass_ = VK_NULL_HANDLE;
    VkRenderPass load_render_pass_ = VK_NULL_HANDLE;
    VkImage color_image_ = VK_NULL_HANDLE;
    VkDeviceMemory color_image_memory_ = VK_NULL_HANDLE;
    VkImageView color_image_view_ = VK_NULL_HANDLE;
    VkImage depth_image_ = VK_NULL_HANDLE;
    VkDeviceMemory depth_image_memory_ = VK_NULL_HANDLE;
    VkImageView depth_image_view_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkFramebuffer framebuffer_ = VK_NULL_HANDLE;
};
