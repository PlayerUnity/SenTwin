#include "VulkanDirectionalShadowDepthPass.h"
#include "VulkanSpotShadowDepthPass.h"
#include "../../scene/LocalLightViewBuilder.h"

#include "../../VulkanBufferUtils.h"
#include "../../core/FrameDiagnostics.h"

#include <fstream>
#include <cstring>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace sentwin::rhi::vulkan {
namespace {

constexpr std::uint32_t kMaxShadowInstances = 65536;

std::vector<char> read_binary(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::ate | std::ios::binary);
    if (!file) throw std::runtime_error("Cannot open shadow shader: " + path.string());
    const auto size = static_cast<std::size_t>(file.tellg());
    std::vector<char> bytes(size);
    file.seekg(0);
    file.read(bytes.data(), static_cast<std::streamsize>(size));
    return bytes;
}

VkShaderModule shader_module(VkDevice device, const std::vector<char>& code) {
    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = code.size();
    info.pCode = reinterpret_cast<const std::uint32_t*>(code.data());
    VkShaderModule module = VK_NULL_HANDLE;
    check_vk(vkCreateShaderModule(device, &info, nullptr, &module),
        "Failed to create shadow vertex shader");
    return module;
}

struct BatchKey {
    VkBuffer vertex;
    VkDeviceSize vertex_offset;
    VkBuffer index;
    VkDeviceSize index_offset;
    VkIndexType index_type;
    std::uint32_t first_index;
    std::uint32_t index_count;
    std::int32_t base_vertex;
    std::uint32_t raster_profile;
    bool operator==(const BatchKey&) const = default;
};

struct BatchKeyHash {
    std::size_t operator()(const BatchKey& key) const noexcept {
        std::size_t value = reinterpret_cast<std::uintptr_t>(key.vertex) ^
            (reinterpret_cast<std::uintptr_t>(key.index) << 1);
        value ^= std::hash<std::uint64_t>{}(key.vertex_offset);
        value ^= std::hash<std::uint64_t>{}(key.index_offset);
        value ^= std::hash<std::uint32_t>{}(key.first_index);
        value ^= std::hash<std::uint32_t>{}(key.index_count);
        value ^= std::hash<std::int32_t>{}(key.base_vertex);
        value ^= std::hash<std::uint32_t>{}(key.raster_profile) << 3;
        return value;
    }
};

std::uint32_t raster_profile(const glm::mat4& model, bool double_sided) {
    if (double_sided) return 2;
    return glm::determinant(glm::mat3(model)) < 0.0f ? 1 : 0;
}

} // namespace

std::vector<ShadowDepthDrawBatch>
VulkanDirectionalShadowDepthPass::build_batches(
    const sentwin::scene::ShadowCasterList& casters,
    std::span<const ShadowGpuDrawItem> items,
    ShadowDepthPassStatistics& statistics) {
    std::set<sentwin::scene::ShadowCasterKey> allowed;
    for (const auto& caster : casters.casters) allowed.insert(caster.key);
    statistics.caster_count = static_cast<std::uint32_t>(allowed.size());
    std::set<sentwin::scene::ShadowCasterKey> submitted;
    std::unordered_map<BatchKey, std::size_t, BatchKeyHash> lookup;
    std::vector<ShadowDepthDrawBatch> batches;
    for (const ShadowGpuDrawItem& item : items) {
        if (!allowed.contains(item.caster_key)) continue;
        if (!item.opaque || !item.casts_shadow ||
            item.vertex_buffer == VK_NULL_HANDLE ||
            item.index_buffer == VK_NULL_HANDLE || item.index_count == 0) {
            ++statistics.rejected_items;
            continue;
        }
        if (!submitted.insert(item.caster_key).second) {
            ++statistics.duplicate_items;
            continue;
        }
        const BatchKey key{item.vertex_buffer, item.vertex_offset,
            item.index_buffer, item.index_offset, item.index_type,
            item.first_index, item.index_count, item.vertex_offset_indices,
            raster_profile(item.model, item.double_sided)};
        auto [found, inserted] = lookup.emplace(key, batches.size());
        if (inserted) {
            batches.push_back({item.vertex_buffer, item.vertex_offset,
                item.index_buffer, item.index_offset, item.index_type,
                item.first_index, item.index_count,
                item.vertex_offset_indices, {}, key.raster_profile});
        }
        batches[found->second].instances.push_back(item.model);
    }
    statistics.shadow_draw_batches = static_cast<std::uint32_t>(batches.size());
    statistics.triangle_estimate = 0;
    for (const auto& batch : batches)
        statistics.triangle_estimate +=
            static_cast<std::uint64_t>(batch.index_count / 3) *
            batch.instances.size();
    return batches;
}

ShadowDepthPassResult VulkanDirectionalShadowDepthPass::initialize(
    VkPhysicalDevice physical_device, VkDevice device,
    std::uint32_t frames, VkRenderPass render_pass,
    const std::filesystem::path& shader_root, VkDescriptorSetLayout material_layout) {
    cleanup();
    physical_device_ = physical_device;
    device_ = device;
    VkShaderModule module = VK_NULL_HANDLE;
    try {
        VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4)};
        VkPipelineLayoutCreateInfo layout{};
        layout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        layout.pushConstantRangeCount = 1;
        layout.pPushConstantRanges = &push;
        check_vk(vkCreatePipelineLayout(device, &layout, nullptr,
            &pipeline_layout_), "Failed to create shadow pipeline layout");
        const auto code = read_binary(shader_root / "shadow_depth.vert.spv");
        module = shader_module(device, code);
        VkPipelineShaderStageCreateInfo stage{};
        stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stage.stage = VK_SHADER_STAGE_VERTEX_BIT;
        stage.module = module;
        stage.pName = "main";
        std::array<VkVertexInputBindingDescription, 2> bindings{{
            {0, sizeof(float) * 13, VK_VERTEX_INPUT_RATE_VERTEX},
            {1, sizeof(glm::mat4), VK_VERTEX_INPUT_RATE_INSTANCE}}};
        std::array<VkVertexInputAttributeDescription, 5> attributes{};
        attributes[0] = {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0};
        for (std::uint32_t i = 0; i < 4; ++i)
            attributes[i + 1] = {i + 1, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
                i * sizeof(glm::vec4)};
        VkPipelineVertexInputStateCreateInfo vertex{};
        vertex.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vertex.vertexBindingDescriptionCount = bindings.size();
        vertex.pVertexBindingDescriptions = bindings.data();
        vertex.vertexAttributeDescriptionCount = attributes.size();
        vertex.pVertexAttributeDescriptions = attributes.data();
        VkPipelineInputAssemblyStateCreateInfo assembly{};
        assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{};
        viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        viewport.viewportCount = viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{};
        raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        raster.lineWidth = 1.0f;
        raster.depthBiasEnable = VK_TRUE;
        VkPipelineMultisampleStateCreateInfo multisample{};
        multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depth{};
        depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        depth.depthTestEnable = depth.depthWriteEnable = VK_TRUE;
        depth.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        std::array<VkDynamicState, 3> dynamics{
            VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
            VK_DYNAMIC_STATE_DEPTH_BIAS};
        VkPipelineDynamicStateCreateInfo dynamic{};
        dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamic.dynamicStateCount = dynamics.size();
        dynamic.pDynamicStates = dynamics.data();
        VkGraphicsPipelineCreateInfo pipeline{};
        pipeline.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        pipeline.stageCount = 1; pipeline.pStages = &stage;
        pipeline.pVertexInputState = &vertex;
        pipeline.pInputAssemblyState = &assembly;
        pipeline.pViewportState = &viewport;
        pipeline.pRasterizationState = &raster;
        pipeline.pMultisampleState = &multisample;
        pipeline.pDepthStencilState = &depth;
        pipeline.pDynamicState = &dynamic;
        pipeline.layout = pipeline_layout_;
        pipeline.renderPass = render_pass;
        const auto create_profiles = [&](auto& profiles) {
            for (std::size_t i = 0; i < profiles.size(); ++i) {
                raster.cullMode = i == 2 ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
                raster.frontFace = i == 1 ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
                check_vk(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1,
                    &pipeline, nullptr, &profiles[i]), "Failed to create directional shadow pipeline");
            }
        };
        create_profiles(pipelines_);
        vkDestroyShaderModule(device, module, nullptr);
        module = VK_NULL_HANDLE;

        // Reuse the exact Spot/Point Alpha shaders and existing material set.
        // Only Mask enables a fragment stage. Opaque retains its old pipeline.
        // A failed optional Mask profile never removes the opaque fallback.
        if(material_layout){
            std::array<VkShaderModule,2> modules{};
            try {
                VkPhysicalDeviceProperties properties{};vkGetPhysicalDeviceProperties(physical_device,&properties);
                const auto& limits=properties.limits;
                if(limits.maxPerStageDescriptorSamplers<6 || limits.maxDescriptorSetSamplers<6 ||
                   limits.maxPerStageDescriptorSampledImages<6 || limits.maxPerStageDescriptorUniformBuffers<1 || limits.maxPerStageResources<7)
                    throw std::runtime_error("Existing material descriptor profile is unavailable for Mask depth");
                VkPipelineLayoutCreateInfo masked_layout=layout;masked_layout.setLayoutCount=1;masked_layout.pSetLayouts=&material_layout;
                check_vk(vkCreatePipelineLayout(device,&masked_layout,nullptr,&mask_layout_),"Directional Mask pipeline layout");
                modules[0]=shader_module(device,read_binary(shader_root/"spot_shadow_depth.vert.spv"));
                modules[1]=shader_module(device,read_binary(shader_root/"spot_shadow_depth.frag.spv"));
                std::array<VkPipelineShaderStageCreateInfo,2> stages{stage,stage};
                stages[0].module=modules[0];stages[1].module=modules[1];stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;
                bindings[1].stride=sizeof(SpotShadowInstance);
                std::array<VkVertexInputAttributeDescription,8> alpha_attributes{{{0,0,VK_FORMAT_R32G32B32_SFLOAT,0},
                    {3,0,VK_FORMAT_R32G32_SFLOAT,36},{4,0,VK_FORMAT_R32G32_SFLOAT,44}}};
                for(uint32_t i=0;i<5;++i)alpha_attributes[3+i]={5+i,1,VK_FORMAT_R32G32B32A32_SFLOAT,i*16};
                vertex.vertexAttributeDescriptionCount=alpha_attributes.size();vertex.pVertexAttributeDescriptions=alpha_attributes.data();
                pipeline.stageCount=2;pipeline.pStages=stages.data();pipeline.layout=mask_layout_;
                create_profiles(mask_pipelines_);
            } catch(const std::exception&) {
                for (auto profile : mask_pipelines_) if (profile) vkDestroyPipeline(device,profile,nullptr);
                if(mask_layout_)vkDestroyPipelineLayout(device,mask_layout_,nullptr);
                mask_pipelines_={};mask_layout_={};
            }
            for(auto m:modules)if(m)vkDestroyShaderModule(device,m,nullptr);
        }
        // One bounded arena, not separate 64B and 80B full-capacity buffers.
        const VkDeviceSize bytes = (mask_supported()?sizeof(SpotShadowInstance):sizeof(glm::mat4)) * kMaxShadowInstances;
        instance_buffers_.resize(frames);
        instance_memories_.resize(frames);
        instance_mapped_.resize(frames);
        for (std::uint32_t i = 0; i < frames; ++i) {
            create_vulkan_buffer(physical_device, device, bytes,
                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                instance_buffers_[i], instance_memories_[i]);
            check_vk(vkMapMemory(device, instance_memories_[i], 0, bytes, 0,
                &instance_mapped_[i]), "Failed to map shadow instance buffer");
        }
        return {};
    } catch (const std::exception& error) {
        if (module) vkDestroyShaderModule(device, module, nullptr);
        cleanup();
        return {false, error.what(), {}};
    }
}

ShadowDepthPassResult VulkanDirectionalShadowDepthPass::execute(
    const ShadowDepthPassInput& input, const ShadowMapResources& target) {
    core::diagnostics::DetailScope profile(core::diagnostics::Stage::ShadowDepthRecord);
    ShadowDepthPassResult result;
    if (!target.valid() || pipelines_[0] == VK_NULL_HANDLE ||
        input.command_buffer == VK_NULL_HANDLE || !input.shadow_view ||
        !input.shadow_view->valid || !input.casters ||
        input.frame_slot >= instance_buffers_.size())
        return {false, "Shadow depth pass input or resources are invalid", {}};
    auto batches = build_batches(*input.casters, input.gpu_draw_items,
        result.statistics);
    // Unknown Alpha never becomes a solid silhouette or a stale previous map.
    // Clear-only is also safe if the optional Mask pipeline is unavailable.
    bool alpha_unavailable=input.alpha_incomplete || (!input.masked_draw_items.empty()&&!mask_supported());
    std::vector<const SpotShadowDrawItem*> masked;
    std::set<scene::ShadowCasterKey> allowed_mask,submitted_mask;
    if(!input.masked_draw_items.empty())for(const auto& caster:input.casters->casters)allowed_mask.insert(caster.key);
    for(const auto& item:input.masked_draw_items){
        const auto& g=item.geometry;const auto& m=item.material;
        if(!allowed_mask.contains(g.caster_key))continue;
        if(m.alpha_mode==assets::AlphaMode::Mask&&!item.descriptor)alpha_unavailable=true;
        if(m.alpha_mode!=assets::AlphaMode::Mask || !g.casts_shadow || !g.vertex_buffer || !g.index_buffer || !g.index_count || !item.descriptor ||
            !scene::valid_local_light_transform(g.model) || !std::isfinite(m.base_color.a) || !std::isfinite(m.alpha_cutoff)){
            ++result.statistics.rejected_items;continue;}
        if(!submitted_mask.insert(g.caster_key).second){++result.statistics.duplicate_items;continue;}
        masked.push_back(&item);
    }
    std::size_t total_instances = 0;
    for (const auto& batch : batches) total_instances += batch.instances.size();
    if(alpha_unavailable){batches.clear();masked.clear();result.diagnostic=input.alpha_incomplete?
        "Directional Mask Alpha/geometry incomplete; cleared/unshadowed for this frame":
        "Directional Mask pipeline unavailable; cleared/unshadowed for this frame";}
    if (total_instances + masked.size() > kMaxShadowInstances) {
        // Still clear/transition the map below. The main pass may bind this
        // newly-created image in the same frame and must never sample an
        // uninitialized layout.
        batches.clear();
        masked.clear();
        result.diagnostic =
            "Shadow instance capacity exceeded; map cleared for this frame";
    }
    result.statistics.caster_count=0;result.statistics.triangle_estimate=0;
    result.statistics.shadow_draw_batches=uint32_t(batches.size());
    for(const auto& batch:batches)result.statistics.triangle_estimate+=uint64_t(batch.index_count/3)*batch.instances.size();
    auto* mapped = static_cast<glm::mat4*>(instance_mapped_[input.frame_slot]);
    std::size_t cursor = 0;
    VkClearValue clear{}; clear.depthStencil = {1.0f, 0};
    VkRenderPassBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    begin.renderPass = target.render_pass;
    begin.framebuffer = target.framebuffer;
    begin.renderArea.extent = {target.resolution, target.resolution};
    begin.clearValueCount = 1; begin.pClearValues = &clear;
    vkCmdBeginRenderPass(input.command_buffer, &begin, VK_SUBPASS_CONTENTS_INLINE);
    core::diagnostics::count(core::diagnostics::Counter::DirectionalShadowFaces);
    VkViewport viewport{0, 0, static_cast<float>(target.resolution),
        static_cast<float>(target.resolution), 0, 1};
    VkRect2D scissor{{0, 0}, {target.resolution, target.resolution}};
    vkCmdSetViewport(input.command_buffer, 0, 1, &viewport);
    vkCmdSetScissor(input.command_buffer, 0, 1, &scissor);
    vkCmdSetDepthBias(input.command_buffer, 1.25f, 0.0f, 1.75f);
    vkCmdPushConstants(input.command_buffer, pipeline_layout_,
        VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4),
        &input.shadow_view->light_view_projection);
    for (const auto& batch : batches) {
        vkCmdBindPipeline(input.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_[batch.raster_profile]);
        std::copy(batch.instances.begin(), batch.instances.end(), mapped + cursor);
        const VkBuffer vertex_buffers[]{batch.vertex_buffer,
            instance_buffers_[input.frame_slot]};
        const VkDeviceSize offsets[]{batch.vertex_offset,
            cursor * sizeof(glm::mat4)};
        vkCmdBindVertexBuffers(input.command_buffer, 0, 2,
            vertex_buffers, offsets);
        vkCmdBindIndexBuffer(input.command_buffer, batch.index_buffer,
            batch.index_offset, batch.index_type);
        vkCmdDrawIndexed(input.command_buffer, batch.index_count,
            static_cast<std::uint32_t>(batch.instances.size()),
            batch.first_index, batch.vertex_offset_indices, 0);
        cursor += batch.instances.size();
        result.statistics.caster_count+=uint32_t(batch.instances.size());
        ++result.statistics.shadow_draw_calls;
        core::diagnostics::count(core::diagnostics::Counter::ShadowDepthDrawCalls);
    }
    if(!masked.empty()){
        vkCmdPushConstants(input.command_buffer,mask_layout_,VK_SHADER_STAGE_VERTEX_BIT,0,sizeof(glm::mat4),&input.shadow_view->light_view_projection);
        const auto mask_start=cursor*sizeof(glm::mat4);size_t mask_cursor=0;
        for(const auto* item:masked){const auto& g=item->geometry;const auto& m=item->material;
            vkCmdBindPipeline(input.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                mask_pipelines_[raster_profile(g.model, m.double_sided)]);
            const SpotShadowInstance instance{g.model,{m.base_color.a,m.alpha_cutoff,float(m.alpha_mode),m.base_color_texture_ref.valid()?1.f:0.f}};
            const auto offset=mask_start+mask_cursor*sizeof(SpotShadowInstance);
            std::memcpy(static_cast<std::byte*>(instance_mapped_[input.frame_slot])+offset,&instance,sizeof(instance));
            vkCmdBindDescriptorSets(input.command_buffer,VK_PIPELINE_BIND_POINT_GRAPHICS,mask_layout_,0,1,&item->descriptor,0,nullptr);
            const VkBuffer buffers[]{g.vertex_buffer,instance_buffers_[input.frame_slot]};const VkDeviceSize offsets[]{g.vertex_offset,offset};
            vkCmdBindVertexBuffers(input.command_buffer,0,2,buffers,offsets);vkCmdBindIndexBuffer(input.command_buffer,g.index_buffer,g.index_offset,g.index_type);
            vkCmdDrawIndexed(input.command_buffer,g.index_count,1,g.first_index,g.vertex_offset_indices,0);++mask_cursor;
            ++result.statistics.shadow_draw_calls;++result.statistics.masked_draw_calls;
            result.statistics.triangle_estimate+=g.index_count/3;
            core::diagnostics::count(core::diagnostics::Counter::ShadowDepthDrawCalls);
        }
        result.statistics.caster_count+=uint32_t(masked.size());
        result.statistics.shadow_draw_batches+=uint32_t(masked.size());
    }
    vkCmdEndRenderPass(input.command_buffer);
    return result;
}

void VulkanDirectionalShadowDepthPass::cleanup() {
    if (device_) {
        for (std::size_t i = 0; i < instance_buffers_.size(); ++i) {
            if (instance_mapped_[i]) vkUnmapMemory(device_, instance_memories_[i]);
            if (instance_buffers_[i]) vkDestroyBuffer(device_, instance_buffers_[i], nullptr);
            if (instance_memories_[i]) vkFreeMemory(device_, instance_memories_[i], nullptr);
        }
        for (auto pipeline : pipelines_) if (pipeline) vkDestroyPipeline(device_, pipeline, nullptr);
        if (pipeline_layout_) vkDestroyPipelineLayout(device_, pipeline_layout_, nullptr);
        for (auto pipeline : mask_pipelines_) if (pipeline) vkDestroyPipeline(device_,pipeline,nullptr);
        if (mask_layout_) vkDestroyPipelineLayout(device_,mask_layout_,nullptr);
    }
    instance_buffers_.clear(); instance_memories_.clear(); instance_mapped_.clear();
    pipelines_ = {}; pipeline_layout_ = VK_NULL_HANDLE;
    mask_pipelines_ = {}; mask_layout_ = VK_NULL_HANDLE;
    physical_device_ = VK_NULL_HANDLE; device_ = VK_NULL_HANDLE;
}

} // namespace sentwin::rhi::vulkan
