#pragma once
#include "../../VulkanOffscreenRenderTarget.h"
#include "VulkanVisibilitySystem.h"
#include "VulkanTextureSystem.h"
#include "../../editor/SelectionOutline.h"

namespace nexus::rhi::vulkan {
// Editor-only GPU overlay. No persistent Scene ownership or independent asset cache.
class VulkanSelectionOutline {
public:
    void initialize(VulkanContext* context, VulkanOffscreenRenderTarget& scene,
                    VkDescriptorSetLayout camera, VkDescriptorSetLayout material,
                    const std::filesystem::path& shaders);
    // Caller completes all in-flight viewport users before resize/cleanup.
    void resize_after_gpu_completion(VulkanOffscreenRenderTarget& scene);
    void cleanup();
    uint32_t record(VkCommandBuffer command, VulkanOffscreenRenderTarget& scene,
                    const VisibleDrawList& draws, const nexus::editor::OutlineSelection& selection,
                    const glm::mat4& view_projection, VulkanTextureSystem& textures);
private:
    void update_images(VulkanOffscreenRenderTarget& scene);
    VulkanContext* context_ = nullptr;
    VulkanOffscreenRenderTarget mask_;
    VkDescriptorSetLayout image_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet images_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline mask_pipeline_ = VK_NULL_HANDLE;
    VkPipeline composite_pipeline_ = VK_NULL_HANDLE;
};
}
