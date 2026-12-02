#include "../VulkanRenderer.h"
#include <fstream>

// Compiled only into the standalone host. Scene/Shadow/UI render into the
// existing Game target; this pass presents it without an ImGui dependency.
void VulkanRenderer::create_player_present_resources(const sentwin::rhi::vulkan::ViewDisplaySource& source) {
    const auto device = context_->device();
    VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layout.bindingCount = 1; layout.pBindings = &binding;
    check_vk(vkCreateDescriptorSetLayout(device, &layout, nullptr, &player_present_layout_), "Player presentation layout failed");
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets = 1; pool.poolSizeCount = 1; pool.pPoolSizes = &size;
    check_vk(vkCreateDescriptorPool(device, &pool, nullptr, &player_present_pool_), "Player presentation pool failed");
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool = player_present_pool_; alloc.descriptorSetCount = 1; alloc.pSetLayouts = &player_present_layout_;
    check_vk(vkAllocateDescriptorSets(device, &alloc, &player_present_binding_.set), "Player presentation descriptor failed");
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = player_present_binding_.set; write.descriptorCount = 1; write.descriptorType = binding.descriptorType; write.pImageInfo = &source.image;
    vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
    VkPipelineLayoutCreateInfo pipelineLayout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pipelineLayout.setLayoutCount = 1; pipelineLayout.pSetLayouts = &player_present_layout_;
    check_vk(vkCreatePipelineLayout(device, &pipelineLayout, nullptr, &player_present_pipeline_layout_), "Player presentation pipeline layout failed");
    auto shader = [&](const char* name) {
        std::ifstream file(editor_runtime_context_.shader_root / name, std::ios::binary | std::ios::ate);
        if (!file) throw std::runtime_error(std::string("Missing packaged Player shader: ") + name);
        const auto bytes = file.tellg();
        if (bytes <= 0 || bytes % 4 != 0) throw std::runtime_error("Invalid packaged Player shader");
        std::vector<char> data(static_cast<size_t>(bytes)); file.seekg(0); file.read(data.data(), bytes);
        return create_shader_module(data);
    };
    const auto vert = shader("player_present.vert.spv");
    VkShaderModule frag = VK_NULL_HANDLE;
    try {
        frag = shader("player_present.frag.spv");
        std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
        for (auto& stage : stages) { stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; stage.pName = "main"; }
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT; stages[0].module = vert;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module = frag;
        VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; viewport.viewportCount = viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; raster.polygonMode = VK_POLYGON_MODE_FILL; raster.cullMode = VK_CULL_MODE_NONE; raster.lineWidth = 1;
        VkPipelineMultisampleStateCreateInfo sample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; sample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        VkPipelineColorBlendAttachmentState attachment{}; attachment.colorWriteMask = 15;
        VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; blend.attachmentCount = 1; blend.pAttachments = &attachment;
        const std::array<VkDynamicState, 2> states{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO}; dynamic.dynamicStateCount = 2; dynamic.pDynamicStates = states.data();
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.stageCount = 2; info.pStages = stages.data(); info.pVertexInputState = &vertex; info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport; info.pRasterizationState = &raster; info.pMultisampleState = &sample;
        info.pDepthStencilState = &depth; info.pColorBlendState = &blend; info.pDynamicState = &dynamic;
        info.layout = player_present_pipeline_layout_; info.renderPass = swapchain_->render_pass();
        check_vk(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &player_present_pipeline_), "Player presentation pipeline failed");
    } catch (...) { if (frag) vkDestroyShaderModule(device, frag, nullptr); vkDestroyShaderModule(device, vert, nullptr); throw; }
    vkDestroyShaderModule(device, frag, nullptr); vkDestroyShaderModule(device, vert, nullptr);
    player_present_binding_.source = source;
}

void VulkanRenderer::cleanup_player_present_resources() {
    const auto device = context_->device(); // caller has completed every in-flight frame
    if (player_present_pipeline_) vkDestroyPipeline(device, player_present_pipeline_, nullptr);
    if (player_present_pipeline_layout_) vkDestroyPipelineLayout(device, player_present_pipeline_layout_, nullptr);
    if (player_present_pool_) vkDestroyDescriptorPool(device, player_present_pool_, nullptr);
    if (player_present_layout_) vkDestroyDescriptorSetLayout(device, player_present_layout_, nullptr);
    player_present_pipeline_ = VK_NULL_HANDLE; player_present_pipeline_layout_ = VK_NULL_HANDLE;
    player_present_pool_ = VK_NULL_HANDLE; player_present_layout_ = VK_NULL_HANDLE; player_present_binding_ = {};
}

bool VulkanRenderer::record_player_present_pass(VkCommandBuffer command, uint32_t index,
    const sentwin::rhi::vulkan::RecordedViewDisplay& output) {
    const std::array<VkClearValue, 2> clear{{{{0, 0, 0, 1}}, {.depthStencil = {1, 0}}}};
    VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    pass.renderPass = swapchain_->render_pass(); pass.framebuffer = swapchain_->framebuffers().at(index);
    pass.renderArea.extent = swapchain_->extent(); pass.clearValueCount = 2; pass.pClearValues = clear.data();
    vkCmdBeginRenderPass(command, &pass, VK_SUBPASS_CONTENTS_INLINE);
    // Binding an image is not evidence of a producer. If the Game render
    // was skipped or replaced, leave the intended black swapchain clear.
    const bool sampled = player_present_binding_.samples(output);
    if (sampled) {
        const VkViewport viewport{0, 0, float(pass.renderArea.extent.width), float(pass.renderArea.extent.height), 0, 1};
        vkCmdSetViewport(command, 0, 1, &viewport); vkCmdSetScissor(command, 0, 1, &pass.renderArea);
        vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, player_present_pipeline_);
        vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, player_present_pipeline_layout_,
            0, 1, &player_present_binding_.set, 0, nullptr);
        // Samples display-linear RGB via the sRGB view. The sRGB backbuffer
        // encodes on store; the Shader must not tone map or encode again.
        vkCmdDraw(command, 3, 1, 0, 0);
    }
    vkCmdEndRenderPass(command);
    return sampled;
}
