#pragma once
#include "../../VulkanOffscreenRenderTarget.h"
#include "../../scene/ViewDisplaySettings.h"
#include <filesystem>
#include <span>

namespace sentwin::rhi::vulkan {
struct ViewDisplayParameters {
    scene::ToneMapping tone_mapping = scene::ToneMapping::LegacyClamp;
    float exposure_ev = 0.0f;
};

// One per view. Immutable source descriptor; only rebind at the existing resize
// fence safe point. Exposure is command-local push data, not shared mapped state.
class VulkanViewDisplaySystem {
public:
    VulkanViewDisplaySystem() = default;
    VulkanViewDisplaySystem(const VulkanViewDisplaySystem&) = delete;
    VulkanViewDisplaySystem& operator=(const VulkanViewDisplaySystem&) = delete;
    void initialize(VulkanContext* context, VulkanOffscreenRenderTarget& hdr,
        VulkanOffscreenRenderTarget& display, const std::filesystem::path& shaders);
    // Existing preview owner supplies one source set per in-flight request;
    // the display pipeline is shared, never rebuilt for parameter dragging.
    void initialize_pipeline(VkDevice device, VkRenderPass output_pass,
        std::span<const uint32_t> vertex, std::span<const uint32_t> fragment);
    VkDescriptorSetLayout source_layout() const noexcept { return set_layout_; }
    void record_source(VkCommandBuffer command, VkRenderPass output_pass, VkFramebuffer output,
        VkExtent2D extent, VkDescriptorSet source, ViewDisplayParameters settings) const;
    void cleanup(); // all frame users must have completed
    void rebind_after_gpu_completion(VulkanOffscreenRenderTarget& hdr);
    void record(VkCommandBuffer command, const VulkanOffscreenRenderTarget& output,
        ViewDisplayParameters settings) const;
private:
    VkDevice device_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet set_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
};
}
