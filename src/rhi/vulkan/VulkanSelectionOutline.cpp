#include "VulkanSelectionOutline.h"
#include "ModelMaterialFlags.h"
#include "../../scene/MeshRendererComponent.h"
#include <array>
#include <cstddef>
#include <fstream>
#include <bit>
#include <chrono>
#include <cstdlib>
#include <string_view>
#include "../../core/Log.h"

namespace sentwin::rhi::vulkan {
namespace {
struct Constants { glm::mat4 model; glm::vec4 color; glm::vec4 factors; glm::vec4 center{0}, half_size{0}; };
static_assert(sizeof(Constants) == 128);
VkShaderModule shader(VkDevice device, const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) throw std::runtime_error("Cannot open selection shader: " + path.string());
    const auto bytes = file.tellg();
    if (bytes <= 0 || size_t(bytes)%4) throw std::runtime_error("Invalid selection shader");
    std::vector<uint32_t> code(size_t(bytes)/4);
    file.seekg(0); file.read(reinterpret_cast<char*>(code.data()), bytes);
    if (!file) throw std::runtime_error("Cannot read selection shader");
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = size_t(bytes); info.pCode = code.data();
    VkShaderModule result{};
    check_vk(vkCreateShaderModule(device, &info, nullptr, &result), "Cannot create selection shader");
    return result;
}
VulkanMaterialTextureDemand demand(const ModelInstanceMaterial& material) {
    VulkanMaterialTextureDemand result;
    result.emissive_factor={material.emissive,1};
    result.normal_scale=material.normal_scale;result.occlusion_strength=material.occlusion_strength;
    // Identical key to the normal pass: reuse its descriptor, not a parallel cache.
    result.texture_refs = {material.base_color_texture_ref,material.normal_texture_ref,
        material.metallic_texture_ref,material.roughness_texture_ref,
        material.occlusion_texture_ref,material.emissive_texture_ref};
    const std::array<ModelInstanceTextureUv,6> uv{material.base_color_uv,material.normal_uv,
        material.metallic_uv,material.roughness_uv,material.occlusion_uv,material.emissive_uv};
    for(size_t i=0;i<uv.size();++i) {
        result.texcoord_sets[i]=uv[i].texcoord_set; result.uv_transforms[i]=uv[i].transform;
    }
    return result;
}
}

void VulkanSelectionOutline::initialize(VulkanContext* context, const VulkanOffscreenRenderTarget& scene,
    VkDescriptorSetLayout camera, VkDescriptorSetLayout material, const std::filesystem::path& shaders) {
    context_ = context;
    const char* view = std::getenv("SENTWIN_SELECTION_VIEW");
    diagnostic_view_ = view && std::string_view(view) == "mask" ? 1u :
        view && std::string_view(view) == "outline" ? 2u :
        view && std::string_view(view) == "depth" ? 3u : 0u;
    const char* trace = std::getenv("SENTWIN_SELECTION_TRACE");
    diagnostic_trace_ = trace && std::string_view(trace) == "1";
    const auto device = context_->device();
    mask_.init(context, scene.extent().width, scene.extent().height);
    ++target_generation_;
    std::array<VkDescriptorSetLayoutBinding,2> bindings{};
    for (uint32_t i=0;i<bindings.size();++i)
        bindings[i] = {i,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
    VkDescriptorSetLayoutCreateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    set.bindingCount = uint32_t(bindings.size()); set.pBindings = bindings.data();
    check_vk(vkCreateDescriptorSetLayout(device,&set,nullptr,&image_layout_),"Cannot create selection image layout");
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,2};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets=1; pool.poolSizeCount=1; pool.pPoolSizes=&size;
    check_vk(vkCreateDescriptorPool(device,&pool,nullptr,&pool_),"Cannot create selection pool");
    VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocate.descriptorPool=pool_; allocate.descriptorSetCount=1; allocate.pSetLayouts=&image_layout_;
    check_vk(vkAllocateDescriptorSets(device,&allocate,&images_),"Cannot allocate selection images");
    std::array<VkDescriptorSetLayout,3> sets{camera,material,image_layout_};
    VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(Constants)};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount=uint32_t(sets.size()); layout.pSetLayouts=sets.data();
    layout.pushConstantRangeCount=1; layout.pPushConstantRanges=&range;
    check_vk(vkCreatePipelineLayout(device,&layout,nullptr,&layout_),"Cannot create selection pipeline layout");
    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler.magFilter=sampler.minFilter=VK_FILTER_NEAREST;
    sampler.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler.addressModeU=sampler.addressModeV=sampler.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.maxLod=0;
    check_vk(vkCreateSampler(device,&sampler,nullptr,&sampler_),"Cannot create selection sampler");
    update_images(scene);

    std::array<VkShaderModule,4> modules{};
    try {
        modules[0]=shader(device,shaders/"selection_mask.vert.spv");
        modules[1]=shader(device,shaders/"selection_mask.frag.spv");
        modules[2]=shader(device,shaders/"player_present.vert.spv");
        modules[3]=shader(device,shaders/"selection_outline.frag.spv");
        std::array<VkPipelineShaderStageCreateInfo,2> stages{};
        for (auto& stage:stages) { stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; stage.pName="main"; }
        stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT; stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;
        VkVertexInputBindingDescription binding{0,sizeof(Vertex),VK_VERTEX_INPUT_RATE_VERTEX};
        std::array<VkVertexInputAttributeDescription,3> attributes{{
            {0,0,VK_FORMAT_R32G32B32_SFLOAT,offsetof(Vertex,position)},
            {3,0,VK_FORMAT_R32G32_SFLOAT,offsetof(Vertex,texcoord0)},
            {4,0,VK_FORMAT_R32G32_SFLOAT,offsetof(Vertex,texcoord1)}}};
        VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vertex.vertexBindingDescriptionCount=1; vertex.pVertexBindingDescriptions=&binding;
        vertex.vertexAttributeDescriptionCount=uint32_t(attributes.size()); vertex.pVertexAttributeDescriptions=attributes.data();
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount=1; viewport.scissorCount=1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        // Double-sided mask also handles mirrored transforms without changing model pipelines.
        raster.polygonMode=VK_POLYGON_MODE_FILL; raster.cullMode=VK_CULL_MODE_NONE; raster.lineWidth=1;
        VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        samples.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depth.depthTestEnable=VK_TRUE; depth.depthWriteEnable=VK_TRUE; depth.depthCompareOp=VK_COMPARE_OP_LESS_OR_EQUAL;
        VkPipelineColorBlendAttachmentState attachment{};
        attachment.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT|VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend.attachmentCount=1; blend.pAttachments=&attachment;
        const std::array<VkDynamicState,2> dynamic_states{VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dynamic.dynamicStateCount=uint32_t(dynamic_states.size()); dynamic.pDynamicStates=dynamic_states.data();
        VkGraphicsPipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        pipeline.stageCount=2; pipeline.pStages=stages.data(); pipeline.pVertexInputState=&vertex;
        pipeline.pInputAssemblyState=&assembly; pipeline.pViewportState=&viewport; pipeline.pRasterizationState=&raster;
        pipeline.pMultisampleState=&samples; pipeline.pDepthStencilState=&depth; pipeline.pColorBlendState=&blend;
        pipeline.pDynamicState=&dynamic; pipeline.layout=layout_; pipeline.renderPass=mask_.render_pass();
        stages[0].module=modules[0]; stages[1].module=modules[1];
        check_vk(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&pipeline,nullptr,&mask_pipeline_),"Cannot create selection mask pipeline");
        vertex.vertexBindingDescriptionCount=0; vertex.vertexAttributeDescriptionCount=0;
        stages[0].module=modules[2]; stages[1].module=modules[3];
        depth.depthTestEnable=VK_FALSE; depth.depthWriteEnable=VK_FALSE;
        attachment.blendEnable=VK_TRUE;
        attachment.srcColorBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA; attachment.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        attachment.colorBlendOp=VK_BLEND_OP_ADD; attachment.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
        attachment.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA; attachment.alphaBlendOp=VK_BLEND_OP_ADD;
        pipeline.renderPass=scene.load_render_pass();
        check_vk(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&pipeline,nullptr,&composite_pipeline_),"Cannot create selection outline pipeline");
    } catch (...) {
        for (auto module:modules) if(module) vkDestroyShaderModule(device,module,nullptr);
        cleanup(); throw;
    }
    for (auto module:modules) vkDestroyShaderModule(device,module,nullptr);
}

void VulkanSelectionOutline::update_images(const VulkanOffscreenRenderTarget& scene) {
    // texelFetch only: the depth sampler must not request linear depth filtering.
    std::array<VkDescriptorImageInfo,2> infos{{
        {sampler_,mask_.color_image_view(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {sampler_,scene.depth_image_view(),VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL}}};
    std::array<VkWriteDescriptorSet,2> writes{};
    for(uint32_t i=0;i<writes.size();++i) {
        writes[i].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; writes[i].dstSet=images_;
        writes[i].dstBinding=i; writes[i].descriptorCount=1;
        writes[i].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; writes[i].pImageInfo=&infos[i];
    }
    vkUpdateDescriptorSets(context_->device(),uint32_t(writes.size()),writes.data(),0,nullptr);
}
void VulkanSelectionOutline::cleanup() {
    if(!context_) return;
    auto device=context_->device();
    if(mask_pipeline_) vkDestroyPipeline(device,mask_pipeline_,nullptr);
    if(composite_pipeline_) vkDestroyPipeline(device,composite_pipeline_,nullptr);
    if(layout_) vkDestroyPipelineLayout(device,layout_,nullptr);
    if(pool_) vkDestroyDescriptorPool(device,pool_,nullptr);
    if(sampler_) vkDestroySampler(device,sampler_,nullptr);
    if(image_layout_) vkDestroyDescriptorSetLayout(device,image_layout_,nullptr);
    mask_.cleanup(); context_=nullptr; mask_pipeline_=composite_pipeline_=VK_NULL_HANDLE;
    layout_=VK_NULL_HANDLE; pool_=VK_NULL_HANDLE; image_layout_=VK_NULL_HANDLE; images_=VK_NULL_HANDLE; sampler_=VK_NULL_HANDLE;
}

uint32_t VulkanSelectionOutline::record(VkCommandBuffer command, const VulkanOffscreenRenderTarget& scene,
    const VisibleDrawList& draws, const sentwin::editor::OutlineSelection& selection,
    const glm::mat4& view_projection, VkDescriptorSet camera, VulkanTextureSystem& textures,
    const std::function<void(sentwin::core::diagnostics::GpuPass, bool)>& marker,
    glm::vec4 color, bool visible_only, glm::vec3 center, glm::vec3 half_size) {
    if(!context_ || !selection.object.valid()) return 0;
    const bool trace = diagnostic_trace_ && diagnostic_reports_ < 64;
    uint64_t set_signature = 1469598103934665603ull;
    uint64_t resource_signature = set_signature, camera_signature = set_signature;
    auto mix = [](uint64_t& hash, uint64_t value) { hash = (hash ^ value) * 1099511628211ull; };
    auto matrix = [&](uint64_t& hash, const glm::mat4& value) {
        for (int c=0;c<4;++c) for (int r=0;r<4;++r)
            mix(hash, std::bit_cast<uint32_t>(value[c][r]));
    };
    if (trace) {
        for (unsigned char c : selection.object.value()) mix(set_signature, c);
        mix(set_signature, selection.node);
        matrix(camera_signature, view_projection);
    }
    auto matches=[&](const auto& draw) {
        if(draw.game_object_id!=selection.object) return false;
        if(selection.node==UINT32_MAX) return true;
        if(!draw.instance) return false;
        const auto& nodes=draw.instance->nodes();
        auto node=draw.node_index;
        for(size_t remaining=nodes.size()+1;remaining>0 && node<nodes.size();--remaining) {
            if(node==selection.node) return true;
            node=nodes[node].parent_index;
        }
        return false;
    };
    const bool whole_object = selection.node == UINT32_MAX;
    bool any=false;
    if (whole_object)
        for(const auto& draw:draws.mesh_renderers) any |= draw.game_object_id==selection.object && draw.mesh_ready;
    for(const auto& draw:draws.chunk_models) any |= matches(draw);
    for(const auto& draw:draws.legacy_models)
        any |= draw.gpu_mesh && !draw.gpu_mesh->skinned() && matches(draw);
    if(!any) return 0;
    const auto extent=mask_.extent();
    std::array<VkClearValue,2> clear{}; clear[1].depthStencil={1,0};
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass=mask_.render_pass(); begin.framebuffer=mask_.framebuffer(); begin.renderArea.extent=extent;
    begin.clearValueCount=uint32_t(clear.size()); begin.pClearValues=clear.data();
    if (marker) marker(sentwin::core::diagnostics::GpuPass::SelectionMask, false);
    vkCmdBeginRenderPass(command,&begin,VK_SUBPASS_CONTENTS_INLINE);
    VkViewport viewport{0,0,float(extent.width),float(extent.height),0,1};
    VkRect2D scissor{{0,0},extent};
    vkCmdSetViewport(command,0,1,&viewport); vkCmdSetScissor(command,0,1,&scissor);
    vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,mask_pipeline_);
    // Borrow the exact current View's camera descriptor, not a CPU-recombined MVP.
    // This binding is explicit per pass/command buffer and retains no descriptor ownership.
    vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,layout_,0,1,&camera,0,nullptr);
    vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,layout_,2,1,&images_,0,nullptr);
    auto bound_material=textures.fallback_handle().bindable_descriptor();
    textures.touch_descriptor(bound_material);
    vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,layout_,1,1,&bound_material,0,nullptr);
    std::optional<Constants> previous;
    auto push=[&](const glm::mat4& transform, const ModelInstanceMaterial& material) {
        // Opaque silhouettes need no material/texture lookup at all. Alpha-tested
        // surfaces use exactly the runtime material descriptor and UV transform.
        const bool alpha=material.alpha_mode!=sentwin::assets::AlphaMode::Opaque;
        if(alpha) {
            auto texture=textures.request_material(demand(material));
            auto descriptor=(texture.valid()?texture:textures.fallback_handle()).bindable_descriptor();
            textures.touch_descriptor(descriptor);
            if(descriptor!=bound_material) {
                vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,layout_,1,1,&descriptor,0,nullptr);
                bound_material=descriptor;
            }
        }
        Constants constants{transform,alpha?material.base_color:glm::vec4(1),
            alpha?glm::vec4(0,0,material.alpha_cutoff,model_material_flags(material,true)):glm::vec4(0)};
        constants.factors.y = visible_only ? 1.0f : float(diagnostic_view_);
        constants.center = glm::vec4(center, 0);
        constants.half_size = glm::vec4(half_size, 0);
        if(!previous || previous->model!=constants.model || previous->color!=constants.color || previous->factors!=constants.factors) {
            vkCmdPushConstants(command,layout_,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(constants),&constants);
            previous=constants;
        }
    };
    VkBuffer bound_vertex=VK_NULL_HANDLE,bound_index=VK_NULL_HANDLE;
    VkDeviceSize bound_vertex_offset=0,bound_index_offset=0;
    uint32_t count=0;
    uint32_t primitive_count=0, chunk_count=0, legacy_count=0;
    for(const auto& draw:draws.mesh_renderers) {
        if(!whole_object || draw.game_object_id!=selection.object || !draw.active || !draw.component || !draw.component->mesh().asset) continue;
        auto* mesh=draw.component->mesh().asset->vulkan_mesh();
        if(!mesh || !mesh->binding_ready()) continue;
        if (trace) { mix(set_signature, 1); matrix(resource_signature, draw.world_transform); }
        ++primitive_count;
        ModelInstanceMaterial material; // Primitive material has no alpha-texture binding.
        push(draw.world_transform,material); mesh->bind(command);
        bound_vertex=bound_index=VK_NULL_HANDLE;
        vkCmdDrawIndexed(command,mesh->index_count(),1,0,0,0); ++count;
    }
    for(const auto& draw:draws.chunk_models) {
        if(!matches(draw) || !draw.instance || !draw.gpu_mesh || !draw.gpu_mesh->validate_chunk_ranges(draw.chunk)) continue;
        const auto& chunk=draw.gpu_mesh->chunks()[draw.chunk];
        if (trace) {
            mix(set_signature, 2); mix(set_signature, draw.gpu_mesh->resource_identity());
            mix(set_signature, draw.node_index); mix(set_signature, draw.chunk); mix(set_signature, draw.lod);
            matrix(resource_signature, draw.transform);
            for (const auto* range : {&chunk.vertex_range, &chunk.index_range}) {
                mix(resource_signature, range->page_id.value); mix(resource_signature, range->generation);
                mix(resource_signature, range->offset); mix(resource_signature, range->size);
            }
            if (diagnostic_reports_ == 0 && chunk_count < 16)
                SENTWIN_TRACE("SelectionDiagnostic.Chunk object='{}' mesh='{}' identity={} node={} chunk={} lod={} vertexPage={} vertexGeneration={} indexPage={} indexGeneration={}",
                    selection.object.value(), draw.gpu_mesh->source_handle().uuid, draw.gpu_mesh->resource_identity(),
                    draw.node_index, draw.chunk, draw.lod, chunk.vertex_range.page_id.value, chunk.vertex_range.generation,
                    chunk.index_range.page_id.value, chunk.index_range.generation);
        }
        ++chunk_count;
        const auto* override = find_model_render_material_override(draw.embedded_materials,
            draw.gpu_mesh->source_handle().uuid, chunk.submesh_index);
        push(draw.transform, override ? *override->surface :
            draw.instance->material(draw.node_index,draw.gpu_mesh->source_handle().uuid,chunk.submesh_index,chunk.material_ref));
        // Same resident ranges and selected LOD as the normal pass; no demand/upload or ownership changes.
        VkDeviceSize offset=chunk.vertex_range.offset;
        if(bound_vertex!=chunk.vertex_range.buffer || bound_vertex_offset!=offset) {
            vkCmdBindVertexBuffers(command,0,1,&chunk.vertex_range.buffer,&offset);
            bound_vertex=chunk.vertex_range.buffer; bound_vertex_offset=offset;
        }
        if(bound_index!=chunk.index_range.buffer || bound_index_offset!=chunk.index_range.offset) {
            vkCmdBindIndexBuffer(command,chunk.index_range.buffer,chunk.index_range.offset,VK_INDEX_TYPE_UINT32);
            bound_index=chunk.index_range.buffer; bound_index_offset=chunk.index_range.offset;
        }
        const auto* lod=draw.lod<chunk.lods.size()?&chunk.lods[draw.lod]:nullptr;
        vkCmdDrawIndexed(command,draw.lod==0?chunk.index_count:(lod?lod->index_count:chunk.index_count),1,
            draw.lod==0?chunk.first_index:(lod?lod->first_index:chunk.first_index),0,0); ++count;
    }
    for(const auto& draw:draws.legacy_models) {
        if(!matches(draw) || !draw.instance || !draw.gpu_mesh || !draw.gpu_mesh->valid() || draw.gpu_mesh->skinned()) continue;
        if (trace) {
            mix(set_signature, 3); mix(set_signature, draw.gpu_mesh->resource_identity());
            mix(set_signature, draw.node_index); matrix(resource_signature, draw.transform);
        }
        ++legacy_count;
        draw.gpu_mesh->bind(command);
        for(uint32_t sub=0;sub<draw.gpu_mesh->submeshes().size();++sub) {
            const auto& submesh=draw.gpu_mesh->submeshes()[sub];
            const auto* override = find_model_render_material_override(draw.embedded_materials,
                draw.gpu_mesh->source_handle().uuid, sub);
            push(draw.transform, override ? *override->surface :
                draw.instance->material(draw.node_index,draw.gpu_mesh->source_handle().uuid,sub,submesh.material_ref));
            vkCmdDrawIndexed(command,submesh.index_count,1,submesh.first_index,submesh.base_vertex,0); ++count;
        }
    }
    vkCmdEndRenderPass(command);
    if (trace) {
        if (diagnostic_frames_) {
            diagnostic_set_changes_ += diagnostic_set_ != set_signature;
            diagnostic_resource_changes_ += diagnostic_resources_ != resource_signature;
            diagnostic_camera_changes_ += diagnostic_camera_ != camera_signature;
        }
        diagnostic_set_ = set_signature; diagnostic_resources_ = resource_signature; diagnostic_camera_ = camera_signature;
        ++diagnostic_frames_;
        const auto now = uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
        if (!diagnostic_reports_ || now - diagnostic_last_report_ms_ >= 1000) {
            SENTWIN_TRACE("SelectionDiagnostic.Frame object='{}' node={} frame={} view={} extent={}x{} targetGeneration={} draws={} primitives={} chunks={} legacyNodes={} setSignature={} resourceTransformSignature={} cameraSignature={} setChanges={} resourceTransformChanges={} cameraChanges={} visibleSignature={} loading={} reportsRemaining={}",
                selection.object.value(), selection.node, diagnostic_frames_, diagnostic_view_, extent.width, extent.height,
                target_generation_, count, primitive_count, chunk_count, legacy_count, set_signature, resource_signature,
                camera_signature, diagnostic_set_changes_, diagnostic_resource_changes_, diagnostic_camera_changes_,
                draws.content_signature, draws.model_loading, 63 - diagnostic_reports_);
            ++diagnostic_reports_; diagnostic_last_report_ms_ = now;
        }
    }
    if (marker) marker(sentwin::core::diagnostics::GpuPass::SelectionMask, true);
    if(!count) return 0;
    if (marker) marker(sentwin::core::diagnostics::GpuPass::SelectionComposite, false);
    begin.renderPass=scene.load_render_pass(); begin.framebuffer=scene.framebuffer();
    begin.clearValueCount=0; begin.pClearValues=nullptr;
    vkCmdBeginRenderPass(command,&begin,VK_SUBPASS_CONTENTS_INLINE);
    vkCmdSetViewport(command,0,1,&viewport); vkCmdSetScissor(command,0,1,&scissor);
    vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,composite_pipeline_);
    vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,layout_,2,1,&images_,0,nullptr);
    const Constants diagnostic_constants{glm::mat4(1), color,
        glm::vec4(visible_only ? 0.0f : float(diagnostic_view_), visible_only ? 1.0f : 0.0f, 0, 0)};
    vkCmdPushConstants(command,layout_,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,
        0,sizeof(diagnostic_constants),&diagnostic_constants);
    vkCmdDraw(command,3,1,0,0);
    vkCmdEndRenderPass(command);
    if (marker) marker(sentwin::core::diagnostics::GpuPass::SelectionComposite, true);
    return count+1;
}
} // namespace sentwin::rhi::vulkan
