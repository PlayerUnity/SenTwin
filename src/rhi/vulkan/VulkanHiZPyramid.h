#pragma once

#include "../../VulkanCommon.h"
#include "../../VulkanContext.h"

#include <filesystem>
#include <vector>

namespace sentwin::rhi::vulkan {

class VulkanHiZPyramid {
public:
    void init(
        VulkanContext* context,
        VkExtent2D extent,
        VkImageView depth_view,
        const std::filesystem::path& shader_root, uint32_t queue_family=UINT32_MAX);
    void recreate(VkExtent2D extent, VkImageView depth_view);
    void cleanup();
    // Establish the descriptor's GENERAL layout even before depth history is valid.
    void record_prepare(VkCommandBuffer command_buffer);
    bool record_build(
        VkCommandBuffer command_buffer,
        uint32_t image_index);

    bool depth_history_valid() const { return depth_history_valid_; }
    void mark_depth_history_valid() { depth_history_valid_ = true; }
    void invalidate() { depth_history_valid_ = false; }
    VkImageView image_view() const { return image_view_; }
    VkSampler sampler() const { return sampler_; }
    uint32_t mip_count() const { return mip_count_; }
    VkExtent2D extent() const { return extent_; }
    double last_build_milliseconds() const {
        return last_build_milliseconds_;
    }
    bool last_build_time_valid() const {return last_build_time_valid_;}

private:
    void cleanup_resources(bool preserve_pipeline);
    void create_resources(VkImageView depth_view);
    VkShaderModule create_shader_module(const std::vector<char>& bytes);

    VulkanContext* context_ = nullptr;
    std::filesystem::path shader_root_;
    VkExtent2D extent_{};
    uint32_t mip_count_ = 0;
    VkImage image_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkImageView image_view_ = VK_NULL_HANDLE;
    std::vector<VkImageView> mip_views_;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptor_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> descriptor_sets_;
    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    bool image_initialized_ = false;
    bool depth_history_valid_ = false;
    VkQueryPool timestamp_query_pool_ = VK_NULL_HANDLE;
    std::vector<bool> timestamp_pending_;
    float timestamp_period_nanoseconds_ = 1.0f;
    uint32_t queue_family_=UINT32_MAX;unsigned timestamp_bits_=0;
    bool last_build_time_valid_=false;
    double last_build_milliseconds_ = 0.0;
};

} // namespace sentwin::rhi::vulkan
