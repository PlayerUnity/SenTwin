#pragma once

#include "VulkanDirectionalShadowSystem.h"
#include "../../scene/ShadowCasterCollector.h"

#include <filesystem>
#include <array>
#include <span>

namespace sentwin::rhi::vulkan {
struct SpotShadowDrawItem;

struct ShadowGpuDrawItem {
    sentwin::scene::ShadowCasterKey caster_key;
    VkBuffer vertex_buffer = VK_NULL_HANDLE;
    VkDeviceSize vertex_offset = 0;
    VkBuffer index_buffer = VK_NULL_HANDLE;
    VkDeviceSize index_offset = 0;
    VkIndexType index_type = VK_INDEX_TYPE_UINT32;
    std::uint32_t first_index = 0;
    std::uint32_t index_count = 0;
    std::int32_t vertex_offset_indices = 0;
    glm::mat4 model{1.0f};
    bool opaque = true;
    bool casts_shadow = true;
    bool double_sided = false;
};

struct ShadowDepthDrawBatch {
    VkBuffer vertex_buffer = VK_NULL_HANDLE;
    VkDeviceSize vertex_offset = 0;
    VkBuffer index_buffer = VK_NULL_HANDLE;
    VkDeviceSize index_offset = 0;
    VkIndexType index_type = VK_INDEX_TYPE_UINT32;
    std::uint32_t first_index = 0;
    std::uint32_t index_count = 0;
    std::int32_t vertex_offset_indices = 0;
    std::vector<glm::mat4> instances;
    std::uint32_t raster_profile = 0;
};

struct ShadowDepthPassStatistics {
    std::uint32_t shadow_draw_batches = 0;
    std::uint32_t shadow_draw_calls = 0;
    std::uint32_t caster_count = 0;
    std::uint64_t triangle_estimate = 0;
    std::uint32_t rejected_items = 0;
    std::uint32_t duplicate_items = 0;
    std::uint32_t masked_draw_calls = 0;
};

struct ShadowDepthPassResult {
    bool success = true;
    std::string diagnostic;
    ShadowDepthPassStatistics statistics;
};

struct ShadowDepthPassInput {
    VkCommandBuffer command_buffer = VK_NULL_HANDLE;
    std::uint32_t frame_slot = 0;
    const sentwin::scene::DirectionalShadowView* shadow_view = nullptr;
    const sentwin::scene::ShadowCasterList* casters = nullptr;
    std::span<const ShadowGpuDrawItem> gpu_draw_items{};
    std::span<const SpotShadowDrawItem> masked_draw_items{};
    bool alpha_incomplete = false;
};

class VulkanDirectionalShadowDepthPass {
public:
    ShadowDepthPassResult initialize(
        VkPhysicalDevice physical_device, VkDevice device,
        std::uint32_t frames_in_flight, VkRenderPass render_pass,
        const std::filesystem::path& shader_root,
        VkDescriptorSetLayout material_layout = VK_NULL_HANDLE);
    void cleanup();
    bool mask_supported() const noexcept { return mask_pipelines_[0] != VK_NULL_HANDLE; }
    ShadowDepthPassResult execute(
        const ShadowDepthPassInput& input,
        const ShadowMapResources& target);

    static std::vector<ShadowDepthDrawBatch> build_batches(
        const sentwin::scene::ShadowCasterList& casters,
        std::span<const ShadowGpuDrawItem> items,
        ShadowDepthPassStatistics& statistics);

private:
    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    std::array<VkPipeline, 3> pipelines_{}; // normal, mirrored, double-sided
    VkPipelineLayout mask_layout_ = VK_NULL_HANDLE;
    std::array<VkPipeline, 3> mask_pipelines_{};
    std::vector<VkBuffer> instance_buffers_;
    std::vector<VkDeviceMemory> instance_memories_;
    std::vector<void*> instance_mapped_;
};

} // namespace sentwin::rhi::vulkan
