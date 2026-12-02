#include "VulkanViewDisplaySystem.h"
#include <array>
#include <fstream>

namespace sentwin::rhi::vulkan {
void VulkanViewDisplaySystem::initialize(VulkanContext* context, VulkanOffscreenRenderTarget& hdr,
    VulkanOffscreenRenderTarget& display, const std::filesystem::path& shaders) try {
    const auto device=context->device();
    const auto read=[&](const char* name) {
        std::ifstream file(shaders/name,std::ios::binary|std::ios::ate);
        if(!file)throw std::runtime_error(std::string("Missing display shader: ")+name);
        const auto bytes=file.tellg();if(bytes<=0||size_t(bytes)%4)throw std::runtime_error("Invalid display shader");
        std::vector<uint32_t> code(size_t(bytes)/4);file.seekg(0);file.read(reinterpret_cast<char*>(code.data()),bytes);
        if(!file)throw std::runtime_error("Cannot read display shader");return code;
    };
    const auto vertex=read("player_present.vert.spv"),fragment=read("view_display.frag.spv");
    initialize_pipeline(device,display.render_pass(),vertex,fragment);
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets=1;pool.poolSizeCount=1;pool.pPoolSizes=&size;
    check_vk(vkCreateDescriptorPool(device,&pool,nullptr,&pool_),"Display descriptor pool failed");
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool=pool_;alloc.descriptorSetCount=1;alloc.pSetLayouts=&set_layout_;
    check_vk(vkAllocateDescriptorSets(device,&alloc,&set_),"Display descriptor allocation failed");
    rebind_after_gpu_completion(hdr);
} catch (...) {cleanup();throw;}

void VulkanViewDisplaySystem::initialize_pipeline(VkDevice device,VkRenderPass output_pass,
    std::span<const uint32_t> vertex,std::span<const uint32_t> fragment) try {
    if(device_ || !device || !output_pass)throw std::runtime_error("Invalid display pipeline initialization");
    device_=device;
    VkDescriptorSetLayoutBinding binding{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
    VkDescriptorSetLayoutCreateInfo sl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    sl.bindingCount=1; sl.pBindings=&binding;
    check_vk(vkCreateDescriptorSetLayout(device,&sl,nullptr,&set_layout_),"Display descriptor layout failed");
    VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT,0,8};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount=1; layout.pSetLayouts=&set_layout_; layout.pushConstantRangeCount=1; layout.pPushConstantRanges=&range;
    check_vk(vkCreatePipelineLayout(device,&layout,nullptr,&layout_),"Display pipeline layout failed");
    auto shader=[&](std::span<const uint32_t> code) {
        if(code.empty()||code.front()!=0x07230203)throw std::runtime_error("Invalid display SPIR-V");
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; info.codeSize=code.size_bytes(); info.pCode=code.data();
        VkShaderModule module{}; check_vk(vkCreateShaderModule(device,&info,nullptr,&module),"Display shader module failed"); return module;
    };
    std::array<VkShaderModule,2> modules{};
    try {
        modules[0]=shader(vertex); modules[1]=shader(fragment);
        std::array<VkPipelineShaderStageCreateInfo,2> stages{};
        for (auto& s:stages) {s.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;s.pName="main";}
        stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;stages[0].module=modules[0];
        stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;stages[1].module=modules[1];
        VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; viewport.viewportCount=viewport.scissorCount=1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; raster.polygonMode=VK_POLYGON_MODE_FILL;raster.cullMode=VK_CULL_MODE_NONE;raster.lineWidth=1;
        VkPipelineMultisampleStateCreateInfo sample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};sample.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        VkPipelineColorBlendAttachmentState attachment{};attachment.colorWriteMask=15;
        VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};blend.attachmentCount=1;blend.pAttachments=&attachment;
        const std::array<VkDynamicState,2> states{VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};dynamic.dynamicStateCount=2;dynamic.pDynamicStates=states.data();
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.stageCount=2;info.pStages=stages.data();info.pVertexInputState=&vertex;info.pInputAssemblyState=&assembly;
        info.pViewportState=&viewport;info.pRasterizationState=&raster;info.pMultisampleState=&sample;
        info.pDepthStencilState=&depth;info.pColorBlendState=&blend;info.pDynamicState=&dynamic;info.layout=layout_;info.renderPass=output_pass;
        check_vk(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&info,nullptr,&pipeline_),"Display graphics pipeline failed");
    } catch (...) {for(auto m:modules)if(m)vkDestroyShaderModule(device,m,nullptr);cleanup();throw;}
    for(auto m:modules) vkDestroyShaderModule(device,m,nullptr);
} catch (...) {
    cleanup();
    throw;
}
void VulkanViewDisplaySystem::rebind_after_gpu_completion(VulkanOffscreenRenderTarget& hdr) {
    VkDescriptorImageInfo image{hdr.sampler(),hdr.color_image_view(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};write.dstSet=set_;write.descriptorCount=1;
    write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&image;
    vkUpdateDescriptorSets(device_,1,&write,0,nullptr);
}
void VulkanViewDisplaySystem::record(VkCommandBuffer command,const VulkanOffscreenRenderTarget& output,ViewDisplayParameters settings) const {
    record_source(command,output.render_pass(),output.framebuffer(),output.extent(),set_,settings);
}
void VulkanViewDisplaySystem::record_source(VkCommandBuffer command,VkRenderPass output_pass,VkFramebuffer output,
    VkExtent2D extent,VkDescriptorSet source,ViewDisplayParameters settings) const {
    const std::array<VkClearValue,2> clear{{{{0,0,0,1}},{.depthStencil={1,0}}}};
    VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};pass.renderPass=output_pass;pass.framebuffer=output;
    pass.renderArea.extent=extent;pass.clearValueCount=2;pass.pClearValues=clear.data();
    vkCmdBeginRenderPass(command,&pass,VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport viewport{0,0,float(extent.width),float(extent.height),0,1};
    vkCmdSetViewport(command,0,1,&viewport);vkCmdSetScissor(command,0,1,&pass.renderArea);
    vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline_);
    vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,layout_,0,1,&source,0,nullptr);
    struct {float ev;uint32_t mode;} constants{settings.exposure_ev,uint32_t(settings.tone_mapping)};
    static_assert(sizeof(constants)==8);
    vkCmdPushConstants(command,layout_,VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(constants),&constants);
    vkCmdDraw(command,3,1,0,0);vkCmdEndRenderPass(command);
}
void VulkanViewDisplaySystem::cleanup() {
    if(!device_)return;const auto device=device_;
    if(pipeline_)vkDestroyPipeline(device,pipeline_,nullptr);
    if(layout_)vkDestroyPipelineLayout(device,layout_,nullptr);
    if(pool_)vkDestroyDescriptorPool(device,pool_,nullptr);
    if(set_layout_)vkDestroyDescriptorSetLayout(device,set_layout_,nullptr);
    pipeline_=VK_NULL_HANDLE;layout_=VK_NULL_HANDLE;pool_=VK_NULL_HANDLE;set_layout_=VK_NULL_HANDLE;set_=VK_NULL_HANDLE;device_=VK_NULL_HANDLE;
}
}
