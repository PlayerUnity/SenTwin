#include "RuntimeUIRenderPass.h"
#include "../../../VulkanBufferUtils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <numeric>
#include <vector>

namespace sentwin::rhi::vulkan {
namespace {

struct alignas(16) UiPushConstants {
    float vertices[3][4]; // pixel xy, texture uv; CPU polygon clipping is shared with hit testing.
    float color[4];
    float viewport[2];
};
static_assert(sizeof(UiPushConstants) == 80); // Within Vulkan's guaranteed 128-byte minimum.
using UiTextPushConstants = UiPushConstants;
struct alignas(16) WorldUiPushConstants {
    float vertices[3][4];
    float color[4];
    float uv01[4];
    float uv2[2];
};
static_assert(sizeof(WorldUiPushConstants) == 96);
static_assert(offsetof(WorldUiPushConstants,color) == offsetof(UiPushConstants,color));

std::vector<char> read_shader(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return {};
    const auto size = file.tellg();
    if (size <= 0 || size % 4 != 0) return {};
    std::vector<char> bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    file.read(bytes.data(), size);
    return file ? bytes : std::vector<char>{};
}

VkShaderModule create_shader(VkDevice device, const std::vector<char>& bytes) {
    if (bytes.empty()) return VK_NULL_HANDLE;
    VkShaderModuleCreateInfo create{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    create.codeSize = bytes.size();
    create.pCode = reinterpret_cast<const std::uint32_t*>(bytes.data());
    VkShaderModule module = VK_NULL_HANDLE;
    return vkCreateShaderModule(device, &create, nullptr, &module) == VK_SUCCESS
        ? module : VK_NULL_HANDLE;
}

VkRect2D clipped_scissor(sentwin::runtime::ui::UiCalculatedRect rect,
    VkExtent2D extent) noexcept {
    const auto left = std::clamp(std::floor(static_cast<double>(rect.min.x)), 0.0,
        static_cast<double>(extent.width));
    const auto top = std::clamp(std::floor(static_cast<double>(rect.min.y)), 0.0,
        static_cast<double>(extent.height));
    const auto right = std::clamp(std::ceil(static_cast<double>(rect.min.x) + rect.size.x), left,
        static_cast<double>(extent.width));
    const auto bottom = std::clamp(std::ceil(static_cast<double>(rect.min.y) + rect.size.y), top,
        static_cast<double>(extent.height));
    return {{static_cast<std::int32_t>(left), static_cast<std::int32_t>(top)},
        {static_cast<std::uint32_t>(right - left),
         static_cast<std::uint32_t>(bottom - top)}};
}

} // namespace

bool RuntimeUIRenderPass::initialize(VkPhysicalDevice physical_device, VkDevice device,
    VkRenderPass compatible_load_pass, const std::filesystem::path& shader_root,
    std::string* error, VkDescriptorSetLayout texture_set_layout, RuntimeUIRenderOptions options) {
    if (ready() || physical_device == VK_NULL_HANDLE || device == VK_NULL_HANDLE ||
        compatible_load_pass == VK_NULL_HANDLE) {
        if (error) *error = "Runtime UI pass requires a valid device and Game View load pass";
        return false;
    }
    device_ = device;
    physical_device_ = physical_device;
    options_ = options;
    const auto vert_bytes = read_shader(shader_root / (options_.world_space ? "runtime_ui_world.vert.spv" : "runtime_ui_rect.vert.spv"));
    const auto frag_bytes = read_shader(shader_root / "runtime_ui_rect.frag.spv");
    VkShaderModule vert = create_shader(device_, vert_bytes);
    VkShaderModule frag = create_shader(device_, frag_bytes);
    if (!vert || !frag) {
        if (error) *error = "Cannot load Runtime UI rectangle shaders";
        if (vert) vkDestroyShaderModule(device_, vert, nullptr);
        if (frag) vkDestroyShaderModule(device_, frag, nullptr);
        cleanup();
        return false;
    }
    VkPushConstantRange range{};
    range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    range.size = options_.world_space ? sizeof(WorldUiPushConstants) : sizeof(UiPushConstants);
    VkPipelineLayoutCreateInfo layout_info{
        VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout_info.pushConstantRangeCount = 1;
    layout_info.pPushConstantRanges = &range;
    if (vkCreatePipelineLayout(device_, &layout_info, nullptr,
            &pipeline_layout_) != VK_SUCCESS) {
        if (error) *error = "Cannot create Runtime UI pipeline layout";
        vkDestroyShaderModule(device_, vert, nullptr);
        vkDestroyShaderModule(device_, frag, nullptr);
        cleanup();
        return false;
    }
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vert;
    stages[0].pName = "main";
    stages[1] = stages[0];
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag;
    VkPipelineVertexInputStateCreateInfo vertex{
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo assembly{
        VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{
        VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    const std::array<VkDynamicState, 2> dynamic_states{
        VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{
        VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = static_cast<std::uint32_t>(dynamic_states.size());
    dynamic.pDynamicStates = dynamic_states.data();
    VkPipelineRasterizationStateCreateInfo raster{
        VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample{
        VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = options_.samples;
    VkPipelineDepthStencilStateCreateInfo depth{
        VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.depthTestEnable = options_.world_space ? VK_TRUE : VK_FALSE;
    depth.depthWriteEnable = VK_FALSE;
    depth.depthCompareOp = options_.depth_compare;
    VkPipelineColorBlendAttachmentState blend_attachment{};
    blend_attachment.blendEnable = VK_TRUE;
    blend_attachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    blend_attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend_attachment.colorBlendOp = VK_BLEND_OP_ADD;
    blend_attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend_attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend_attachment.alphaBlendOp = VK_BLEND_OP_ADD;
    blend_attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT |
        VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
        VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blend{
        VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = 1;
    blend.pAttachments = &blend_attachment;
    VkGraphicsPipelineCreateInfo pipeline{
        VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipeline.stageCount = 2;
    pipeline.pStages = stages;
    pipeline.pVertexInputState = &vertex;
    pipeline.pInputAssemblyState = &assembly;
    pipeline.pViewportState = &viewport;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &multisample;
    pipeline.pDepthStencilState = &depth;
    pipeline.pColorBlendState = &blend;
    pipeline.pDynamicState = &dynamic;
    pipeline.layout = pipeline_layout_;
    pipeline.renderPass = compatible_load_pass;
    pipeline.subpass = 0;
    const VkResult created = vkCreateGraphicsPipelines(device_,
        VK_NULL_HANDLE, 1, &pipeline, nullptr, &pipeline_);
    vkDestroyShaderModule(device_, vert, nullptr);
    vkDestroyShaderModule(device_, frag, nullptr);
    if (created != VK_SUCCESS) {
        if (error) *error = "Cannot create Runtime UI graphics pipeline";
        cleanup();
        return false;
    }
    VkFormatProperties format_properties{};
    vkGetPhysicalDeviceFormatProperties(physical_device_, VK_FORMAT_R8_UNORM,
        &format_properties);
    if (!(format_properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)) {
        if (error) *error = "R8 sampled images are unavailable for UI text";
        cleanup(); return false;
    }
    VkDescriptorSetLayoutBinding binding{};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo set_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    set_info.bindingCount = 1;
    set_info.pBindings = &binding;
    if (vkCreateDescriptorSetLayout(device_, &set_info, nullptr, &text_set_layout_) != VK_SUCCESS) {
        if (error) *error = "Cannot create UI font descriptor layout";
        cleanup(); return false;
    }
    VkDescriptorPoolSize pool_size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 128};
    VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pool_info.maxSets = 128;
    pool_info.poolSizeCount = 1;
    pool_info.pPoolSizes = &pool_size;
    if (vkCreateDescriptorPool(device_, &pool_info, nullptr, &text_descriptor_pool_) != VK_SUCCESS) {
        if (error) *error = "Cannot create UI font descriptor pool";
        cleanup(); return false;
    }
    VkSamplerCreateInfo sampler_info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler_info.magFilter = VK_FILTER_LINEAR;
    sampler_info.minFilter = VK_FILTER_LINEAR;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.maxLod = 0;
    if (vkCreateSampler(device_, &sampler_info, nullptr, &text_sampler_) != VK_SUCCESS) {
        if (error) *error = "Cannot create UI font sampler";
        cleanup(); return false;
    }
    range.size = options_.world_space ? sizeof(WorldUiPushConstants) : sizeof(UiTextPushConstants);
    layout_info.setLayoutCount = 1;
    layout_info.pSetLayouts = &text_set_layout_;
    if (vkCreatePipelineLayout(device_, &layout_info, nullptr,
            &text_pipeline_layout_) != VK_SUCCESS) {
        if (error) *error = "Cannot create UI text pipeline layout";
        cleanup(); return false;
    }
    vert = create_shader(device_, read_shader(shader_root / (options_.world_space ? "runtime_ui_world.vert.spv" : "runtime_ui_text.vert.spv")));
    frag = create_shader(device_, read_shader(shader_root / "runtime_ui_text.frag.spv"));
    if (!vert || !frag) {
        if (vert) vkDestroyShaderModule(device_, vert, nullptr);
        if (frag) vkDestroyShaderModule(device_, frag, nullptr);
        if (error) *error = "Cannot load Runtime UI text shaders";
        cleanup(); return false;
    }
    stages[0].module = vert;
    stages[1].module = frag;
    pipeline.layout = text_pipeline_layout_;
    const auto text_created = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE,
        1, &pipeline, nullptr, &text_pipeline_);
    vkDestroyShaderModule(device_, vert, nullptr);
    vkDestroyShaderModule(device_, frag, nullptr);
    if (text_created != VK_SUCCESS) {
        if (error) *error = "Cannot create Runtime UI text pipeline";
        cleanup(); return false;
    }
    if (texture_set_layout != VK_NULL_HANDLE) {
        range.size = options_.world_space ? sizeof(WorldUiPushConstants) : sizeof(UiPushConstants);
        layout_info.setLayoutCount = 1;
        layout_info.pSetLayouts = &texture_set_layout;
        if (vkCreatePipelineLayout(device_, &layout_info, nullptr,
                &texture_pipeline_layout_) != VK_SUCCESS) {
            if (error) *error = "Cannot create Runtime UI Texture pipeline layout";
            cleanup(); return false;
        }
        vert = create_shader(device_, read_shader(shader_root / (options_.world_space ? "runtime_ui_world.vert.spv" : "runtime_ui_texture.vert.spv")));
        frag = create_shader(device_, read_shader(shader_root / "runtime_ui_texture.frag.spv"));
        if (!vert || !frag) {
            if (vert) vkDestroyShaderModule(device_, vert, nullptr);
            if (frag) vkDestroyShaderModule(device_, frag, nullptr);
            if (error) *error = "Cannot load Runtime UI Texture shaders";
            cleanup(); return false;
        }
        stages[0].module = vert;
        stages[1].module = frag;
        pipeline.layout = texture_pipeline_layout_;
        const auto texture_created = vkCreateGraphicsPipelines(device_,
            VK_NULL_HANDLE, 1, &pipeline, nullptr, &texture_pipeline_);
        vkDestroyShaderModule(device_, vert, nullptr);
        vkDestroyShaderModule(device_, frag, nullptr);
        if (texture_created != VK_SUCCESS) {
            if (error) *error = "Cannot create Runtime UI Texture pipeline";
            cleanup(); return false;
        }
    }
    return true;
}

void RuntimeUIRenderPass::cleanup() noexcept {
    if (device_ != VK_NULL_HANDLE) {
        for (auto& staging_list : text_staging_) {
            for (auto& staging : staging_list) {
                if (staging.buffer) vkDestroyBuffer(device_, staging.buffer, nullptr);
                if (staging.memory) vkFreeMemory(device_, staging.memory, nullptr);
            }
            staging_list.clear();
        }
        for (auto& pages : text_pages_) {
            for (auto& page : pages) release_page(page);
            pages.clear();
        }
        if (text_pipeline_) vkDestroyPipeline(device_, text_pipeline_, nullptr);
        if (text_pipeline_layout_)
            vkDestroyPipelineLayout(device_, text_pipeline_layout_, nullptr);
        if (text_sampler_) vkDestroySampler(device_, text_sampler_, nullptr);
        if (text_descriptor_pool_)
            vkDestroyDescriptorPool(device_, text_descriptor_pool_, nullptr);
        if (text_set_layout_)
            vkDestroyDescriptorSetLayout(device_, text_set_layout_, nullptr);
        if (texture_pipeline_) vkDestroyPipeline(device_, texture_pipeline_, nullptr);
        if (texture_pipeline_layout_)
            vkDestroyPipelineLayout(device_, texture_pipeline_layout_, nullptr);
        if (pipeline_) vkDestroyPipeline(device_, pipeline_, nullptr);
        if (pipeline_layout_)
            vkDestroyPipelineLayout(device_, pipeline_layout_, nullptr);
    }
    pipeline_ = VK_NULL_HANDLE;
    pipeline_layout_ = VK_NULL_HANDLE;
    text_pipeline_ = VK_NULL_HANDLE;
    text_pipeline_layout_ = VK_NULL_HANDLE;
    text_sampler_ = VK_NULL_HANDLE;
    text_descriptor_pool_ = VK_NULL_HANDLE;
    text_set_layout_ = VK_NULL_HANDLE;
    texture_pipeline_ = VK_NULL_HANDLE;
    texture_pipeline_layout_ = VK_NULL_HANDLE;
    physical_device_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
}

void RuntimeUIRenderPass::release_page(AtlasPageGpu& page) noexcept {
    if (page.descriptor && text_descriptor_pool_)
        vkFreeDescriptorSets(device_, text_descriptor_pool_, 1, &page.descriptor);
    if (page.view) vkDestroyImageView(device_, page.view, nullptr);
    if (page.image) vkDestroyImage(device_, page.image, nullptr);
    if (page.memory) vkFreeMemory(device_, page.memory, nullptr);
    page = {};
}

bool RuntimeUIRenderPass::update_text_page(VkCommandBuffer command_buffer,
    std::uint32_t frame, const sentwin::runtime::ui::FontAtlasPageUpdate& update) {
    if (frame >= kMaxFramesInFlight || update.width == 0 || update.height == 0 ||
        update.pixels.size() != static_cast<std::size_t>(update.width) * update.height)
        return false;
    auto& pages = text_pages_[frame];
    if (pages.size() <= update.page) pages.resize(update.page + 1);
    auto& page = pages[update.page];
    if (page.generation != update.generation || page.image == VK_NULL_HANDLE) {
        // This frame slot's fence was waited before recording. Other slots own
        // independent images/descriptors and may still be in flight.
        release_page(page);
        try {
            create_vulkan_image(physical_device_, device_, update.width, update.height,
                VK_FORMAT_R8_UNORM, VK_IMAGE_TILING_OPTIMAL,
                VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, page.image, page.memory);
            page.view = create_vulkan_image_view(device_, page.image,
                VK_FORMAT_R8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT);
        } catch (...) { release_page(page); return false; }
        VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocate.descriptorPool = text_descriptor_pool_;
        allocate.descriptorSetCount = 1;
        allocate.pSetLayouts = &text_set_layout_;
        if (vkAllocateDescriptorSets(device_, &allocate, &page.descriptor) != VK_SUCCESS) {
            release_page(page); return false;
        }
        VkDescriptorImageInfo image_info{text_sampler_, page.view,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = page.descriptor;
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &image_info;
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
        page.generation = update.generation;
        ++resource_statistics_.atlas_page_creations;
    }
    if (page.revision == update.revision) return true;
    StagingGpu staging;
    try {
        create_vulkan_buffer(physical_device_, device_, update.pixels.size(),
            VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            staging.buffer, staging.memory);
        ++resource_statistics_.staging_buffer_creations;
    } catch (...) {
        if (staging.buffer != VK_NULL_HANDLE)
            vkDestroyBuffer(device_, staging.buffer, nullptr);
        if (staging.memory != VK_NULL_HANDLE)
            vkFreeMemory(device_, staging.memory, nullptr);
        return false;
    }
    void* mapped = nullptr;
    if (vkMapMemory(device_, staging.memory, 0, update.pixels.size(), 0, &mapped) != VK_SUCCESS) {
        vkDestroyBuffer(device_, staging.buffer, nullptr);
        vkFreeMemory(device_, staging.memory, nullptr);
        return false;
    }
    std::memcpy(mapped, update.pixels.data(), update.pixels.size());
    vkUnmapMemory(device_, staging.memory);
    text_staging_[frame].push_back(staging); // retire only after this frame fence.
    VkImageMemoryBarrier to_transfer{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    to_transfer.oldLayout = page.shader_read_layout
        ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
    to_transfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    to_transfer.srcAccessMask = page.shader_read_layout ? VK_ACCESS_SHADER_READ_BIT : 0;
    to_transfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    to_transfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_transfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_transfer.image = page.image;
    to_transfer.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    to_transfer.subresourceRange.levelCount = 1;
    to_transfer.subresourceRange.layerCount = 1;
    vkCmdPipelineBarrier(command_buffer, page.shader_read_layout
        ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
        1, &to_transfer);
    VkBufferImageCopy region{};
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent = {update.width, update.height, 1};
    vkCmdCopyBufferToImage(command_buffer, staging.buffer, page.image,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    VkImageMemoryBarrier to_shader = to_transfer;
    to_shader.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    to_shader.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    to_shader.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    to_shader.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr,
        1, &to_shader);
    page.shader_read_layout = true;
    page.revision = update.revision;
    ++resource_statistics_.atlas_uploads;
    return true;
}

std::size_t RuntimeUIRenderPass::record(VkCommandBuffer command_buffer,
    const VulkanOffscreenRenderTarget& target,
    std::span<const RuntimeUIImageDraw> image_draws,
    std::span<const sentwin::runtime::ui::UiTextGlyphDraw> text_glyphs,
    const sentwin::runtime::ui::RuntimeGlyphAtlas* atlas,
    std::uint32_t frame_index, std::uint64_t atlas_epoch,
    std::span<const RuntimeUIWorldCanvasDraw> world_canvases) {
    last_image_draws_ = last_text_draws_ = 0;
    if (!ready() || command_buffer == VK_NULL_HANDLE ||
        (image_draws.empty() && text_glyphs.empty()) ||
        target.extent().width == 0 || target.extent().height == 0)
        return 0;
    const std::uint32_t frame = frame_index % kMaxFramesInFlight;
    // The renderer already waited for this slot's fence before recording.
    for (auto& staging : text_staging_[frame]) {
        if (staging.buffer) vkDestroyBuffer(device_, staging.buffer, nullptr);
        if (staging.memory) vkFreeMemory(device_, staging.memory, nullptr);
    }
    text_staging_[frame].clear();
    if (text_atlas_epoch_[frame] != atlas_epoch) {
        for (auto& page : text_pages_[frame]) release_page(page);
        text_pages_[frame].clear();
        text_atlas_epoch_[frame] = atlas_epoch;
    }
    if (atlas && text_pipeline_) {
        std::vector<bool> needed(atlas->page_count(), false);
        for (const auto& glyph : text_glyphs)
            if (atlas->valid(glyph.glyph) && glyph.glyph.page < needed.size())
                needed[glyph.glyph.page] = true;
        for (std::uint32_t page = 0; page < needed.size(); ++page) {
            if (!needed[page]) continue;
            const auto revision = atlas->page_revision(page);
            if (page < text_pages_[frame].size() &&
                text_pages_[frame][page].revision == revision &&
                text_pages_[frame][page].image) continue;
            (void)update_text_page(command_buffer, frame, atlas->snapshot_page(page));
        }
    }
    struct Item { bool text; std::size_t index; std::int32_t sort; std::uint64_t paint;
        std::int32_t control; const RuntimeUIWorldCanvasDraw* canvas = nullptr; };
    std::vector<Item> items;
    items.reserve(image_draws.size() + text_glyphs.size());
    for (std::size_t i = 0; i < image_draws.size(); ++i)
        items.push_back({false, i, image_draws[i].command.canvas_sort_order,
            image_draws[i].command.paint_order,
            image_draws[i].command.control_order});
    if (atlas && text_pipeline_) for (std::size_t i = 0; i < text_glyphs.size(); ++i)
        items.push_back({true, i, text_glyphs[i].canvas_sort_order,
            text_glyphs[i].paint_order, text_glyphs[i].control_order});
    if (options_.world_space) {
        for (auto& item : items) {
            const auto& id = item.text ? text_glyphs[item.index].canvas_id : image_draws[item.index].command.canvas_id;
            const auto canvas = std::ranges::find(world_canvases, id, &RuntimeUIWorldCanvasDraw::canvas_id);
            if (canvas != world_canvases.end()) item.canvas = &*canvas;
        }
        std::erase_if(items, [](const Item& item) { return !item.canvas; });
    }
    std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (a.sort != b.sort) return a.sort < b.sort;
        if (a.canvas && b.canvas && a.canvas->canvas_id != b.canvas->canvas_id) {
            if (a.canvas->view_depth != b.canvas->view_depth) return a.canvas->view_depth > b.canvas->view_depth;
            return a.canvas->canvas_id < b.canvas->canvas_id;
        }
        if (a.paint != b.paint) return a.paint < b.paint;
        return a.control < b.control;
    });
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass = target.load_render_pass();
    begin.framebuffer = target.framebuffer();
    begin.renderArea.extent = target.extent();
    vkCmdBeginRenderPass(command_buffer, &begin, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport viewport{};
    viewport.width = static_cast<float>(target.extent().width);
    viewport.height = static_cast<float>(target.extent().height);
    viewport.maxDepth = 1.0f;
    vkCmdSetViewport(command_buffer, 0, 1, &viewport);
    std::size_t draws = 0;
    VkPipeline bound_pipeline = VK_NULL_HANDLE;
    const RuntimeUIWorldCanvasDraw* current_canvas = nullptr;
    const auto emit = [&](const auto& geometry, VkPipelineLayout layout,
        sentwin::runtime::ui::UiColor color, std::array<float,4> uv) {
        for (std::size_t i=1;i+1<geometry.size();++i) {
            UiPushConstants constants{};
            const std::array indices{std::size_t{0},i,i+1};
            for (int v=0;v<3;++v) {
                const auto& vertex=geometry[indices[v]];
                constants.vertices[v][0]=vertex.pixel.x; constants.vertices[v][1]=vertex.pixel.y;
                constants.vertices[v][2]=uv[0]+vertex.uv.x*uv[2]; constants.vertices[v][3]=uv[1]+vertex.uv.y*uv[3];
            }
            constants.color[0]=color.r; constants.color[1]=color.g; constants.color[2]=color.b; constants.color[3]=color.a;
            constants.viewport[0]=viewport.width; constants.viewport[1]=viewport.height;
            if (current_canvas) {
                WorldUiPushConstants world{};
                std::copy_n(constants.color,4,world.color);
                for (int v=0;v<3;++v) {
                    const auto position = current_canvas->local_to_clip * glm::vec4(constants.vertices[v][0],constants.vertices[v][1],0,1);
                    for(int k=0;k<4;++k) world.vertices[v][k]=position[k];
                    float* uv_target = v==2 ? world.uv2 : world.uv01+v*2;
                    uv_target[0]=constants.vertices[v][2];uv_target[1]=constants.vertices[v][3];
                }
                vkCmdPushConstants(command_buffer,layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(world),&world);
            } else {
                vkCmdPushConstants(command_buffer,layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(constants),&constants);
            }
            vkCmdDraw(command_buffer,3,1,0,0); ++draws;
        }
    };
    for (const auto& item : items) {
        current_canvas = item.canvas;
        const auto clip = item.text ? text_glyphs[item.index].clip_rect :
            image_draws[item.index].command.clip_rect;
        const auto scissor = options_.world_space ? VkRect2D{{0,0},target.extent()} : clipped_scissor(clip, target.extent());
        if (scissor.extent.width == 0 || scissor.extent.height == 0) continue;
        const bool textured = !item.text && texture_pipeline_ != VK_NULL_HANDLE &&
            image_draws[item.index].texture_descriptor != VK_NULL_HANDLE;
        const bool solid_text = item.text && text_glyphs[item.index].solid;
        const VkPipeline desired = solid_text ? pipeline_ : item.text ? text_pipeline_ :
            textured ? texture_pipeline_ : pipeline_;
        if (desired != bound_pipeline) {
            vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, desired);
            bound_pipeline = desired;
        }
        vkCmdSetScissor(command_buffer, 0, 1, &scissor);
        if (item.text) {
            const auto& glyph = text_glyphs[item.index];
            if (glyph.solid) {
                const auto geometry = sentwin::runtime::ui::ui_clipped_quad(
                    glyph.screen_rect, glyph.transform, glyph.clip_polygon, glyph.clip_rect);
                emit(geometry, pipeline_layout_, glyph.color, {0,0,1,1});
                ++last_text_draws_;
                continue;
            }
            if (!atlas->valid(glyph.glyph) ||
                glyph.glyph.page >= text_pages_[frame].size()) continue;
            const auto& page = text_pages_[frame][glyph.glyph.page];
            if (!page.image || page.generation != glyph.glyph.page_generation ||
                page.revision != atlas->page_revision(glyph.glyph.page)) continue;
            vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                text_pipeline_layout_, 0, 1, &page.descriptor, 0, nullptr);
            const float inverse = 1.0f / static_cast<float>(atlas->page_size());
            const auto geometry=sentwin::runtime::ui::ui_clipped_quad(glyph.screen_rect,glyph.transform,glyph.clip_polygon,glyph.clip_rect);
            emit(geometry,text_pipeline_layout_,glyph.color,{glyph.glyph.x*inverse,glyph.glyph.y*inverse,
                glyph.glyph.metrics.width*inverse,glyph.glyph.metrics.height*inverse});
            ++last_text_draws_;
            continue;
        }
        const auto& image_draw = image_draws[item.index];
        const auto& command = image_draw.command;
        if (textured)
            vkCmdBindDescriptorSets(command_buffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS, texture_pipeline_layout_,
                0, 1, &image_draw.texture_descriptor, 0, nullptr);
        const auto geometry=sentwin::runtime::ui::ui_clipped_quad(command.screen_rect,command.transform,command.clip_polygon,command.clip_rect);
        emit(geometry,textured?texture_pipeline_layout_:pipeline_layout_,command.color,{0,0,1,1});
        ++last_image_draws_;
    }
    vkCmdEndRenderPass(command_buffer);
    return draws;
}

} // namespace sentwin::rhi::vulkan
