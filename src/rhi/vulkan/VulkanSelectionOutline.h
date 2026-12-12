#pragma once
#include "../../VulkanOffscreenRenderTarget.h"
#include "VulkanVisibilitySystem.h"
#include "VulkanTextureSystem.h"
#include "../../editor/SelectionOutline.h"
#include "../../core/GpuPassDiagnostics.h"
#include <functional>

namespace sentwin::rhi::vulkan {
// GPU overlay. No persistent Scene ownership or independent asset cache.
class VulkanSelectionOutline {
public:
    void initialize(VulkanContext* context, const VulkanOffscreenRenderTarget& scene,
                    VkDescriptorSetLayout camera, VkDescriptorSetLayout material,
                    const std::filesystem::path& shaders);
    // Caller completes all in-flight viewport users before cleanup.
    void cleanup();
    bool ready() const noexcept { return context_ != nullptr; }
    uint32_t record(VkCommandBuffer command, const VulkanOffscreenRenderTarget& scene,
                    const VisibleDrawList& draws, const sentwin::editor::OutlineSelection& selection,
                    const glm::mat4& view_projection, VkDescriptorSet camera,
                    VulkanTextureSystem& textures,
                    const std::function<void(sentwin::core::diagnostics::GpuPass, bool)>& marker = {},
                    glm::vec4 color = {1.0f, 0.38f, 0.04f, 1.0f}, bool visible_only = false,
                    glm::vec3 center = {}, glm::vec3 half_size = {});
private:
    void update_images(const VulkanOffscreenRenderTarget& scene);
    VulkanContext* context_ = nullptr;
    VulkanOffscreenRenderTarget mask_;
    VkDescriptorSetLayout image_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet images_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline mask_pipeline_ = VK_NULL_HANDLE;
    VkPipeline composite_pipeline_ = VK_NULL_HANDLE;
    // Opt-in diagnostics only; no Scene state, image readback or cross-frame resource ownership.
    uint32_t diagnostic_view_ = 0; // 0 composite, 1 raw mask, 2 outline on black
    bool diagnostic_trace_ = false;
    uint64_t target_generation_ = 0;
    uint64_t diagnostic_frames_ = 0;
    uint64_t diagnostic_set_ = 0, diagnostic_resources_ = 0, diagnostic_camera_ = 0;
    uint64_t diagnostic_set_changes_ = 0, diagnostic_resource_changes_ = 0, diagnostic_camera_changes_ = 0;
    uint64_t diagnostic_last_report_ms_ = 0;
    uint32_t diagnostic_reports_ = 0;
};
}
