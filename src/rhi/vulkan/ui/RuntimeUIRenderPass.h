#pragma once

#include "../../../VulkanCommon.h"
#include "../../../VulkanOffscreenRenderTarget.h"
#include "../../../runtime/ui/UIDrawCommand.h"
#include "../../../runtime/ui/UITextLayout.h"

#include <filesystem>
#include <array>
#include <span>
#include <string>
#include <vector>

namespace nexus::rhi::vulkan {

struct RuntimeUIImageDraw {
    nexus::runtime::ui::UIDrawCommand command;
    VkDescriptorSet texture_descriptor = VK_NULL_HANDLE;
};

// Screen-space Game View overlay. No model buffer, descriptor, visibility or
// SceneRenderData dependency. One fullscreen-compatible pipeline, with each
// solid rectangle supplied by push constants and a clipped scissor.
class RuntimeUIRenderPass {
public:
    bool initialize(VkPhysicalDevice physical_device, VkDevice device,
        VkRenderPass compatible_load_pass,
        const std::filesystem::path& shader_root, std::string* error = nullptr,
        VkDescriptorSetLayout texture_set_layout = VK_NULL_HANDLE);
    void cleanup() noexcept; // Caller must first wait for in-flight frames.
    std::size_t record(VkCommandBuffer command_buffer,
        const VulkanOffscreenRenderTarget& target,
        std::span<const RuntimeUIImageDraw> image_draws,
        std::span<const nexus::runtime::ui::UiTextGlyphDraw> text_glyphs = {},
        const nexus::runtime::ui::RuntimeGlyphAtlas* atlas = nullptr,
        std::uint32_t frame_index = 0,
        std::uint64_t atlas_epoch = 0);
    bool ready() const noexcept { return pipeline_ != VK_NULL_HANDLE; }
    std::size_t last_image_draws() const noexcept { return last_image_draws_; }
    std::size_t last_text_draws() const noexcept { return last_text_draws_; }

private:
    std::size_t last_image_draws_ = 0, last_text_draws_ = 0;
    VkDevice device_ = VK_NULL_HANDLE;
    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout text_set_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool text_descriptor_pool_ = VK_NULL_HANDLE;
    VkSampler text_sampler_ = VK_NULL_HANDLE;
    VkPipelineLayout text_pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline text_pipeline_ = VK_NULL_HANDLE;
    VkPipelineLayout texture_pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline texture_pipeline_ = VK_NULL_HANDLE;
    struct AtlasPageGpu {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkDescriptorSet descriptor = VK_NULL_HANDLE;
        std::uint64_t generation = 0;
        std::uint64_t revision = 0;
        bool shader_read_layout = false;
    };
    struct StagingGpu { VkBuffer buffer = VK_NULL_HANDLE; VkDeviceMemory memory = VK_NULL_HANDLE; };
    std::array<std::vector<AtlasPageGpu>, kMaxFramesInFlight> text_pages_;
    std::array<std::vector<StagingGpu>, kMaxFramesInFlight> text_staging_;
    std::array<std::uint64_t, kMaxFramesInFlight> text_atlas_epoch_{};
    void release_page(AtlasPageGpu& page) noexcept;
    bool update_text_page(VkCommandBuffer command_buffer, std::uint32_t frame,
        const nexus::runtime::ui::FontAtlasPageUpdate& update);
};

} // namespace nexus::rhi::vulkan
