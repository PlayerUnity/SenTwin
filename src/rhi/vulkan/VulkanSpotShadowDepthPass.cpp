#include "VulkanSpotShadowDepthPass.h"
#include "../../VulkanBufferUtils.h"
#include "../../scene/LocalLightViewBuilder.h"
#include "../../core/FrameDiagnostics.h"
#include <fstream>
#include <cstring>
#include <map>
#include <tuple>
namespace sentwin::rhi::vulkan {
bool VulkanSpotShadowDepthPass::initialize(VkPhysicalDevice physical,VkDevice device,std::uint32_t frames,VkRenderPass pass,
    VkDescriptorSetLayout material_layout,const std::filesystem::path& root,std::string* error) {
    cleanup();device_=device;std::array<VkShaderModule,2> modules{};
    try {
        VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT,0,sizeof(glm::mat4)};
        VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};layout.setLayoutCount=1;layout.pSetLayouts=&material_layout;
        layout.pushConstantRangeCount=1;layout.pPushConstantRanges=&push;check_vk(vkCreatePipelineLayout(device,&layout,nullptr,&layout_),"Spot shadow pipeline layout");
        const char* files[]{"spot_shadow_depth.vert.spv","spot_shadow_depth.frag.spv"};
        std::array<VkPipelineShaderStageCreateInfo,2> stages{};
        for(int i=0;i<2;++i){std::ifstream in(root/files[i],std::ios::binary|std::ios::ate);if(!in)throw std::runtime_error("Missing spot depth Shader");
            const auto size=in.tellg();if(size<=0||size%4)throw std::runtime_error("Invalid spot depth SPIR-V");std::vector<std::uint32_t> code(std::size_t(size)/4);
            in.seekg(0);in.read(reinterpret_cast<char*>(code.data()),size);if(!in)throw std::runtime_error("Unreadable spot depth Shader");
            VkShaderModuleCreateInfo m{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};m.codeSize=std::size_t(size);m.pCode=code.data();
            check_vk(vkCreateShaderModule(device,&m,nullptr,&modules[i]),"Spot depth Shader");stages[i]={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
            stages[i].stage=i?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT;stages[i].module=modules[i];stages[i].pName="main";}
        std::array<VkVertexInputBindingDescription,2> bindings{{{0,52,VK_VERTEX_INPUT_RATE_VERTEX},{1,sizeof(SpotShadowInstance),VK_VERTEX_INPUT_RATE_INSTANCE}}};
        std::array<VkVertexInputAttributeDescription,8> attributes{{{0,0,VK_FORMAT_R32G32B32_SFLOAT,0},{3,0,VK_FORMAT_R32G32_SFLOAT,36},{4,0,VK_FORMAT_R32G32_SFLOAT,44}}};
        for(std::uint32_t i=0;i<5;++i)attributes[3+i]={5+i,1,VK_FORMAT_R32G32B32A32_SFLOAT,i*16};
        VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};vertex.vertexBindingDescriptionCount=2;vertex.pVertexBindingDescriptions=bindings.data();
        vertex.vertexAttributeDescriptionCount=attributes.size();vertex.pVertexAttributeDescriptions=attributes.data();
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};viewport.viewportCount=viewport.scissorCount=1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};raster.polygonMode=VK_POLYGON_MODE_FILL;raster.lineWidth=1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};depth.depthTestEnable=depth.depthWriteEnable=VK_TRUE;depth.depthCompareOp=VK_COMPARE_OP_LESS_OR_EQUAL;
        std::array<VkDynamicState,2> states{VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};dynamic.dynamicStateCount=2;dynamic.pDynamicStates=states.data();
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};info.stageCount=2;info.pStages=stages.data();info.pVertexInputState=&vertex;
        info.pInputAssemblyState=&assembly;info.pViewportState=&viewport;info.pRasterizationState=&raster;info.pMultisampleState=&ms;info.pDepthStencilState=&depth;
        info.pDynamicState=&dynamic;info.layout=layout_;info.renderPass=pass;
        for(int i=0;i<3;++i){raster.cullMode=i==2?VK_CULL_MODE_NONE:VK_CULL_MODE_BACK_BIT;raster.frontFace=i==1?VK_FRONT_FACE_CLOCKWISE:VK_FRONT_FACE_COUNTER_CLOCKWISE;
            check_vk(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&info,nullptr,&pipelines_[i]),"Spot depth pipeline");}
        for(auto& m:modules){vkDestroyShaderModule(device,m,nullptr);m={};}
        frames_.resize(frames);
        for(auto& f:frames_){create_vulkan_buffer(physical,device,sizeof(SpotShadowInstance)*kMaxInstances,VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,f.buffer,f.memory);
            check_vk(vkMapMemory(device,f.memory,0,VK_WHOLE_SIZE,0,&f.mapped),"Spot depth instances");}
        return true;
    } catch(const std::exception& e){for(auto m:modules)if(m)vkDestroyShaderModule(device,m,nullptr);if(error)*error=e.what();cleanup();return false;}
}
ShadowDepthPassResult VulkanSpotShadowDepthPass::execute(VkCommandBuffer command,const glm::mat4& matrix,const ShadowMapResources& target,
    std::span<const SpotShadowDrawItem> draws) {
    core::diagnostics::DetailScope profile(core::diagnostics::Stage::ShadowDepthRecord);
    if(!target.valid()||!layout_||frame_>=frames_.size())return {false,"Spot depth target unavailable",{}};
    ShadowDepthPassResult out;
    using Key=std::tuple<VkBuffer,VkDeviceSize,VkBuffer,VkDeviceSize,VkIndexType,std::uint32_t,std::uint32_t,std::int32_t,VkDescriptorSet,int,float,float,int,bool>;
    struct Batch {const SpotShadowDrawItem* draw;std::vector<SpotShadowInstance> instances;int pipeline;};
    std::map<Key,std::size_t> lookup;std::vector<Batch> batches;std::uint32_t count=0;
    for(const auto& item:draws){const auto& g=item.geometry;const auto& m=item.material;
        if(m.alpha_mode==assets::AlphaMode::Blend || !g.casts_shadow || !g.vertex_buffer || !g.index_buffer || !g.index_count || !item.descriptor ||
            !scene::valid_local_light_transform(g.model) || !std::isfinite(m.base_color.a) || !std::isfinite(m.alpha_cutoff)){++out.statistics.rejected_items;continue;}
        const bool mirror=glm::determinant(glm::mat3(g.model))<0;int pipeline=m.double_sided?2:mirror?1:0;
        Key key{g.vertex_buffer,g.vertex_offset,g.index_buffer,g.index_offset,g.index_type,g.first_index,g.index_count,g.vertex_offset_indices,item.descriptor,
            pipeline,m.base_color.a,m.alpha_cutoff,int(m.alpha_mode),m.base_color_texture_ref.valid()};
        const auto [found,added]=lookup.emplace(key,batches.size());if(added)batches.push_back({&item,{},pipeline});
        batches[found->second].instances.push_back({g.model,{m.base_color.a,m.alpha_cutoff,float(m.alpha_mode),m.base_color_texture_ref.valid()?1.f:0.f}});++count;
        if(count>kMaxInstances-cursor_){batches.clear();count=0;out.success=false;out.diagnostic="Spot shadow frame instance budget exceeded; cleared/unshadowed";break;}
    }
    const VkClearValue clear{.depthStencil={1,0}};VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};begin.renderPass=target.render_pass;begin.framebuffer=target.framebuffer;
    begin.renderArea.extent={target.resolution,target.resolution};begin.clearValueCount=1;begin.pClearValues=&clear;vkCmdBeginRenderPass(command,&begin,VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport viewport{0,0,float(target.resolution),float(target.resolution),0,1};const VkRect2D scissor{{0,0},{target.resolution,target.resolution}};
    core::diagnostics::count(core::diagnostics::Counter::LocalShadowFaces);
    vkCmdSetViewport(command,0,1,&viewport);vkCmdSetScissor(command,0,1,&scissor);vkCmdPushConstants(command,layout_,VK_SHADER_STAGE_VERTEX_BIT,0,64,&matrix);
    for(const auto& batch:batches){const auto& d=*batch.draw;const auto& g=d.geometry;
        std::memcpy(static_cast<SpotShadowInstance*>(frames_[frame_].mapped)+cursor_,batch.instances.data(),batch.instances.size()*sizeof(SpotShadowInstance));
        vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipelines_[batch.pipeline]);vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,layout_,0,1,&d.descriptor,0,nullptr);
        const VkBuffer buffers[]{g.vertex_buffer,frames_[frame_].buffer};const VkDeviceSize offsets[]{g.vertex_offset,static_cast<VkDeviceSize>(cursor_)*sizeof(SpotShadowInstance)};
        vkCmdBindVertexBuffers(command,0,2,buffers,offsets);vkCmdBindIndexBuffer(command,g.index_buffer,g.index_offset,g.index_type);
        vkCmdDrawIndexed(command,g.index_count,std::uint32_t(batch.instances.size()),g.first_index,g.vertex_offset_indices,0);
        core::diagnostics::count(core::diagnostics::Counter::ShadowDepthDrawCalls);
        cursor_+=std::uint32_t(batch.instances.size());++out.statistics.shadow_draw_calls;out.statistics.triangle_estimate+=g.index_count/3*batch.instances.size();
    }
    vkCmdEndRenderPass(command);out.statistics.caster_count=count;out.statistics.shadow_draw_batches=batches.size();return out;
}
void VulkanSpotShadowDepthPass::cleanup(){if(device_){for(auto& f:frames_){if(f.mapped)vkUnmapMemory(device_,f.memory);if(f.buffer)vkDestroyBuffer(device_,f.buffer,nullptr);if(f.memory)vkFreeMemory(device_,f.memory,nullptr);}
    for(auto p:pipelines_)if(p)vkDestroyPipeline(device_,p,nullptr);if(layout_)vkDestroyPipelineLayout(device_,layout_,nullptr);}frames_.clear();pipelines_={};layout_={};device_={};}
}
