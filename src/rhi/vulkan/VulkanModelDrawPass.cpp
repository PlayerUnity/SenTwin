#include "VulkanModelDrawPass.h"
#include "../../assets/model/SkeletonAsset.h"
#include "GpuTimestampRecorder.h"
#include "ModelDrawBindingState.h"
#include "ModelMaterialFlags.h"
#include "../../core/FrameDiagnostics.h"

namespace fd = sentwin::core::diagnostics;

#include "../../VulkanBufferUtils.h"
#include "../../core/Log.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sentwin::rhi::vulkan {
namespace {

// Reuse exclusive FrameDiagnostics scopes (including mapped-buffer writes),
// rather than timing the whole batch traversal as "dynamic update".
struct InstanceUpdateStatistics {
    double& total;
    double before = fd::state.stages[static_cast<size_t>(fd::Stage::InstanceUpdate)];
    ~InstanceUpdateStatistics() {
        if (fd::state.active)
            total += fd::state.stages[static_cast<size_t>(fd::Stage::InstanceUpdate)] - before;
    }
};

void hash_combine(uint64_t& seed, uint64_t value) {
    seed ^= value + 0x9e3779b97f4a7c15ull +
        (seed << 6) + (seed >> 2);
}


std::vector<char> read_shader_file(const std::string& filename) {
    std::ifstream file(filename, std::ios::ate | std::ios::binary);
    if (!file.is_open())
        throw std::runtime_error(
            "Failed to open shader file: " + filename);
    const size_t size = static_cast<size_t>(file.tellg());
    std::vector<char> bytes(size);
    file.seekg(0);
    file.read(bytes.data(), static_cast<std::streamsize>(size));
    return bytes;
}

VkShaderModule create_shader_module(
    VkDevice device,
    const std::vector<char>& code) {
    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = code.size();
    info.pCode = reinterpret_cast<const uint32_t*>(code.data());
    VkShaderModule module = VK_NULL_HANDLE;
    check_vk(
        vkCreateShaderModule(device, &info, nullptr, &module),
        "Failed to create occlusion shader module");
    return module;
}

} // namespace

void VulkanModelDrawPass::init(
    VkPhysicalDevice physical_device,
    VkDevice device,
    size_t frame_count,
    VulkanHiZPyramid* scene_hiz,
    VulkanHiZPyramid* game_hiz,
    const std::filesystem::path& shader_root,
    bool multi_draw_indirect_enabled,
    bool draw_indirect_count_enabled,
    bool draw_indirect_count_uses_khr,uint32_t queue_family) {
    cleanup();
    physical_device_ = physical_device;
    device_ = device;
    const VkDescriptorSetLayoutBinding palette_binding{
        0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo palette_layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    palette_layout.bindingCount = 1;
    palette_layout.pBindings = &palette_binding;
    check_vk(vkCreateDescriptorSetLayout(device_, &palette_layout, nullptr, &skin_palette_layout_),
        "Failed to create skin palette descriptor layout");
    scene_hiz_ = scene_hiz;
    game_hiz_ = game_hiz;
    if (shader_root.empty() || !shader_root.is_absolute())
        throw std::invalid_argument(
            "Model Draw ShaderRoot must come from EditorRuntimeContext");
    shader_root_ = shader_root.lexically_normal();
    multi_draw_indirect_enabled_ = multi_draw_indirect_enabled;
    draw_indirect_count_enabled_ =
        draw_indirect_count_enabled;
    draw_indirect_count_uses_khr_ =
        draw_indirect_count_uses_khr;
    if (draw_indirect_count_uses_khr_) {
        draw_indexed_indirect_count_khr_ =
            reinterpret_cast<
                PFN_vkCmdDrawIndexedIndirectCountKHR>(
                vkGetDeviceProcAddr(
                    device_,
                    "vkCmdDrawIndexedIndirectCountKHR"));
        if (!draw_indexed_indirect_count_khr_) {
            draw_indirect_count_enabled_ = false;
            SENTWIN_WARN(
                "VK_KHR_draw_indirect_count entry point is missing; "
                "using fixed-count indirect fallback");
        }
    }
    uint32_t queue_family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(
        physical_device_, &queue_family_count, nullptr);
    std::vector<VkQueueFamilyProperties> queue_families(
        queue_family_count);
    vkGetPhysicalDeviceQueueFamilyProperties(
        physical_device_, &queue_family_count,
        queue_families.data());
    for (const auto& family : queue_families) {
        if ((family.queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0) {
            meshlet_compute_supported_ =
                (family.queueFlags & VK_QUEUE_COMPUTE_BIT) != 0;
            break;
        }
    }
    if(queue_family<queue_families.size())meshlet_compute_supported_=(queue_families[queue_family].queueFlags&VK_QUEUE_COMPUTE_BIT)!=0;
    const auto timestamp_capability=timestamp_support(physical_device_,queue_family);
    timestamp_bits_=timestamp_capability.state==gd::GpuSampleState::Valid?timestamp_capability.bits:0;
    create_frame_resources(frame_count);
}

void VulkanModelDrawPass::cleanup() {
    cleanup_occlusion_resources();
    cleanup_indirect_buffers();
    cleanup_instance_buffers();
    if (skin_palette_layout_) vkDestroyDescriptorSetLayout(device_, skin_palette_layout_, nullptr);
    skin_palette_layout_ = VK_NULL_HANDLE;
    physical_device_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
    scene_hiz_ = nullptr;
    game_hiz_ = nullptr;
    multi_draw_indirect_enabled_ = false;
    draw_indirect_count_enabled_ = false;
    draw_indirect_count_uses_khr_ = false;
    draw_indexed_indirect_count_khr_ = nullptr;
    meshlet_compute_supported_ = false;
    scene_draw_batch_cache_ = {};
    game_draw_batch_cache_ = {};
    begin_frame();
}

void VulkanModelDrawPass::recreate_frame_resources(size_t frame_count) {
    if (device_ == VK_NULL_HANDLE || physical_device_ == VK_NULL_HANDLE)
        return;
    cleanup_occlusion_resources();
    cleanup_indirect_buffers();
    cleanup_instance_buffers();
    scene_draw_batch_cache_ = {};
    game_draw_batch_cache_ = {};
    create_frame_resources(frame_count);
}

void VulkanModelDrawPass::create_frame_resources(size_t frame_count) {
    create_instance_buffers(frame_count);
    create_indirect_buffers(frame_count);
    create_occlusion_resources(frame_count);
}

void VulkanModelDrawPass::create_instance_buffers(size_t frame_count) {
    instance_updates_.reset(frame_count);
    instance_buffers_.resize(frame_count, VK_NULL_HANDLE);
    instance_buffer_memories_.resize(frame_count, VK_NULL_HANDLE);
    instance_buffers_mapped_.resize(frame_count, nullptr);
    constexpr VkDeviceSize instance_bytes = sizeof(GpuInstanceData) * kMaximumGpuInstances;
    constexpr VkDeviceSize skin_bytes = 2 * 64 * sentwin::assets::kSkinBoneLimit * sizeof(glm::mat4);
    const VkDeviceSize bytes = instance_bytes + skin_bytes;
    const VkDescriptorPoolSize palette_size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, static_cast<uint32_t>(frame_count)};
    VkDescriptorPoolCreateInfo palette_pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    palette_pool.maxSets = static_cast<uint32_t>(frame_count);
    palette_pool.poolSizeCount = 1;
    palette_pool.pPoolSizes = &palette_size;
    check_vk(vkCreateDescriptorPool(device_, &palette_pool, nullptr, &skin_palette_pool_),
        "Failed to create skin palette descriptor pool");
    std::vector<VkDescriptorSetLayout> layouts(frame_count, skin_palette_layout_);
    skin_palette_sets_.resize(frame_count);
    VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocate.descriptorPool = skin_palette_pool_;
    allocate.descriptorSetCount = static_cast<uint32_t>(frame_count);
    allocate.pSetLayouts = layouts.data();
    check_vk(vkAllocateDescriptorSets(device_, &allocate, skin_palette_sets_.data()),
        "Failed to allocate skin palette descriptors");
    for (size_t index = 0; index < frame_count; ++index) {
        create_vulkan_buffer(
            physical_device_,
            device_,
            bytes,
            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            instance_buffers_[index],
            instance_buffer_memories_[index]);
        check_vk(
            vkMapMemory(
                device_,
                instance_buffer_memories_[index],
                0,
                bytes,
                0,
                &instance_buffers_mapped_[index]),
            "Failed to map GPU instance buffer");
        const VkDescriptorBufferInfo palette{instance_buffers_[index], instance_bytes, skin_bytes};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = skin_palette_sets_[index];
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &palette;
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
        const GpuInstanceData identity{
            glm::mat4(1.0f),
            glm::mat4(1.0f),
            glm::vec4(1.0f),
            glm::vec4(0.0f, 1.0f, 0.5f, 0.0f),
        };
        std::memcpy(
            instance_buffers_mapped_[index],
            &identity,
            sizeof(identity));
    }
    SENTWIN_INFO(
        "GPU instance buffers created: {} instances per frame",
        kMaximumGpuInstances);
}

void VulkanModelDrawPass::cleanup_instance_buffers() {
    if (device_ == VK_NULL_HANDLE) return;
    if (skin_palette_pool_) vkDestroyDescriptorPool(device_, skin_palette_pool_, nullptr);
    skin_palette_pool_ = VK_NULL_HANDLE;
    skin_palette_sets_.clear();
    for (size_t index = 0; index < instance_buffers_.size(); ++index) {
        if (index < instance_buffers_mapped_.size() &&
            instance_buffers_mapped_[index] != nullptr)
            vkUnmapMemory(device_, instance_buffer_memories_[index]);
        if (instance_buffers_[index] != VK_NULL_HANDLE)
            vkDestroyBuffer(device_, instance_buffers_[index], nullptr);
        if (instance_buffer_memories_[index] != VK_NULL_HANDLE)
            vkFreeMemory(
                device_, instance_buffer_memories_[index], nullptr);
    }
    instance_buffers_.clear();
    instance_buffer_memories_.clear();
    instance_buffers_mapped_.clear();
    instance_updates_.reset(0);
}

void VulkanModelDrawPass::create_indirect_buffers(size_t frame_count) {
    indirect_updates_.reset(frame_count);
    indirect_buffers_.resize(frame_count, VK_NULL_HANDLE);
    indirect_buffer_memories_.resize(frame_count, VK_NULL_HANDLE);
    indirect_buffers_mapped_.resize(frame_count, nullptr);
    const VkDeviceSize bytes =
        sizeof(VkDrawIndexedIndirectCommand) *
        kMaximumMeshletDrawCommands;
    for (size_t index = 0; index < frame_count; ++index) {
        create_vulkan_buffer(
            physical_device_,
            device_,
            bytes,
            VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            indirect_buffers_[index],
            indirect_buffer_memories_[index]);
        check_vk(
            vkMapMemory(
                device_,
                indirect_buffer_memories_[index],
                0,
                bytes,
                0,
                &indirect_buffers_mapped_[index]),
            "Failed to map Meshlet indirect buffer");
    }
    SENTWIN_INFO(
        "Meshlet indirect buffers created: {} commands per frame",
        kMaximumMeshletDrawCommands);
}

void VulkanModelDrawPass::cleanup_indirect_buffers() {
    if (device_ == VK_NULL_HANDLE) return;
    for (size_t index = 0; index < indirect_buffers_.size(); ++index) {
        if (index < indirect_buffers_mapped_.size() &&
            indirect_buffers_mapped_[index] != nullptr)
            vkUnmapMemory(device_, indirect_buffer_memories_[index]);
        if (indirect_buffers_[index] != VK_NULL_HANDLE)
            vkDestroyBuffer(device_, indirect_buffers_[index], nullptr);
        if (indirect_buffer_memories_[index] != VK_NULL_HANDLE)
            vkFreeMemory(
                device_, indirect_buffer_memories_[index], nullptr);
    }
    indirect_buffers_.clear();
    indirect_buffer_memories_.clear();
    indirect_buffers_mapped_.clear();
    indirect_updates_.reset(0);
}

void VulkanModelDrawPass::create_occlusion_resources(
    size_t frame_count) {
    if (!meshlet_compute_supported_) {
        SENTWIN_WARN(
            "GPU Meshlet Visibility unavailable: selected Graphics "
            "Queue has no Compute capability; using Chunk Indexed fallback");
        return;
    }
    VkPhysicalDeviceProperties physical_properties{};
    vkGetPhysicalDeviceProperties(
        physical_device_, &physical_properties);
    timestamp_period_nanoseconds_ =
        physical_properties.limits.timestampPeriod;
    // This legacy policy pool writes intermediate compute/graphics stages.
    // Without this capability only TOP/BOTTOM are guaranteed; the independent
    // Profiler pool still works there. Missing policy timing must not mean 0ms.
    if(!physical_properties.limits.timestampComputeAndGraphics)timestamp_bits_=0;
    VkQueryPoolCreateInfo query_pool_info{};
    query_pool_info.sType =
        VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    query_pool_info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    query_pool_info.queryCount =
        static_cast<uint32_t>(frame_count * 12);
    if(timestamp_bits_ && vkCreateQueryPool(device_,&query_pool_info,nullptr,&cull_timestamp_query_pool_)!=VK_SUCCESS)cull_timestamp_query_pool_=VK_NULL_HANDLE;
    scene_cull_timestamp_pending_.assign(frame_count, false);
    game_cull_timestamp_pending_.assign(frame_count, false);
    scene_previous_hi_z_enabled_.assign(frame_count, false);
    game_previous_hi_z_enabled_.assign(frame_count, false);
    occlusion_candidate_buffers_.resize(
        frame_count, VK_NULL_HANDLE);
    occlusion_candidate_memories_.resize(
        frame_count, VK_NULL_HANDLE);
    occlusion_candidate_mapped_.resize(frame_count, nullptr);
    occlusion_visibility_buffers_.resize(
        frame_count, VK_NULL_HANDLE);
    occlusion_visibility_memories_.resize(
        frame_count, VK_NULL_HANDLE);
    occlusion_count_buffers_.resize(frame_count, VK_NULL_HANDLE);
    occlusion_count_memories_.resize(frame_count, VK_NULL_HANDLE);
    occlusion_count_mapped_.resize(frame_count, nullptr);
    occlusion_mask_buffers_.resize(frame_count, VK_NULL_HANDLE);
    occlusion_mask_memories_.resize(frame_count, VK_NULL_HANDLE);
    scene_cull_readback_batches_.resize(frame_count);
    game_cull_readback_batches_.resize(frame_count);
    const VkDeviceSize candidate_bytes =
        sizeof(GpuOcclusionCandidate) *
        kMaximumMeshletDrawCommands;
    for (size_t index = 0; index < frame_count; ++index) {
        create_vulkan_buffer(
            physical_device_,
            device_,
            candidate_bytes,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            occlusion_candidate_buffers_[index],
            occlusion_candidate_memories_[index]);
        check_vk(
            vkMapMemory(
                device_,
                occlusion_candidate_memories_[index],
                0,
                candidate_bytes,
                0,
                &occlusion_candidate_mapped_[index]),
            "Failed to map occlusion candidate buffer");
        create_vulkan_buffer(
            physical_device_,
            device_,
            sizeof(uint32_t) * 4 * kMaximumMeshletDrawCommands,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
            occlusion_visibility_buffers_[index],
            occlusion_visibility_memories_[index]);
        const VkDeviceSize output_bytes =
            sizeof(uint32_t) * 2 *
            kMaximumMeshletDrawCommands;
        create_vulkan_buffer(
            physical_device_, device_, output_bytes,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            occlusion_count_buffers_[index],
            occlusion_count_memories_[index]);
        check_vk(
            vkMapMemory(
                device_, occlusion_count_memories_[index],
                0, output_bytes, 0,
                &occlusion_count_mapped_[index]),
            "Failed to map Meshlet visibility count buffer");
        create_vulkan_buffer(
            physical_device_, device_, output_bytes,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
            occlusion_mask_buffers_[index],
            occlusion_mask_memories_[index]);
    }

    std::array<VkDescriptorSetLayoutBinding, 7> bindings{};
    bindings[0] = {
        0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[1] = {
        1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[2] = {
        2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[3] = {
        3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    for (uint32_t binding = 4; binding < bindings.size(); ++binding) {
        bindings[binding] = {
            binding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    }
    VkDescriptorSetLayoutCreateInfo layout{};
    layout.sType =
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout.bindingCount = static_cast<uint32_t>(bindings.size());
    layout.pBindings = bindings.data();
    check_vk(
        vkCreateDescriptorSetLayout(
            device_, &layout, nullptr,
            &occlusion_descriptor_layout_),
        "Failed to create occlusion descriptor layout");

    std::array<VkDescriptorPoolSize, 2> pool_sizes{{
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            static_cast<uint32_t>(frame_count * 2)},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            static_cast<uint32_t>(frame_count * 12)},
    }};
    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.maxSets = static_cast<uint32_t>(frame_count * 2);
    pool.poolSizeCount =
        static_cast<uint32_t>(pool_sizes.size());
    pool.pPoolSizes = pool_sizes.data();
    check_vk(
        vkCreateDescriptorPool(
            device_, &pool, nullptr,
            &occlusion_descriptor_pool_),
        "Failed to create occlusion descriptor pool");

    std::vector<VkDescriptorSetLayout> layouts(
        frame_count * 2, occlusion_descriptor_layout_);
    std::vector<VkDescriptorSet> sets(frame_count * 2);
    VkDescriptorSetAllocateInfo allocate{};
    allocate.sType =
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate.descriptorPool = occlusion_descriptor_pool_;
    allocate.descriptorSetCount =
        static_cast<uint32_t>(sets.size());
    allocate.pSetLayouts = layouts.data();
    check_vk(
        vkAllocateDescriptorSets(
            device_, &allocate, sets.data()),
        "Failed to allocate occlusion descriptor sets");
    scene_occlusion_descriptor_sets_.assign(
        sets.begin(), sets.begin() + frame_count);
    game_occlusion_descriptor_sets_.assign(
        sets.begin() + frame_count, sets.end());

    VkPushConstantRange push{
        VK_SHADER_STAGE_COMPUTE_BIT,
        0,
        sizeof(OcclusionPushConstants)};
    VkPipelineLayoutCreateInfo pipeline_layout{};
    pipeline_layout.sType =
        VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipeline_layout.setLayoutCount = 1;
    pipeline_layout.pSetLayouts =
        &occlusion_descriptor_layout_;
    pipeline_layout.pushConstantRangeCount = 1;
    pipeline_layout.pPushConstantRanges = &push;
    check_vk(
        vkCreatePipelineLayout(
            device_, &pipeline_layout, nullptr,
            &occlusion_pipeline_layout_),
        "Failed to create occlusion pipeline layout");

    const std::vector<char> shader = read_shader_file(
        (shader_root_ / "occlusion_cull.comp.spv").string());
    const VkShaderModule module =
        create_shader_module(device_, shader);
    VkComputePipelineCreateInfo pipeline{};
    pipeline.sType =
        VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipeline.stage.sType =
        VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pipeline.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    pipeline.stage.module = module;
    pipeline.stage.pName = "main";
    pipeline.layout = occlusion_pipeline_layout_;
    const VkResult pipeline_result =
        vkCreateComputePipelines(
            device_, VK_NULL_HANDLE, 1, &pipeline,
            nullptr, &occlusion_pipeline_);
    vkDestroyShaderModule(device_, module, nullptr);
    if (pipeline_result != VK_SUCCESS) {
        occlusion_pipeline_ = VK_NULL_HANDLE;
        SENTWIN_WARN(
            "GPU Meshlet Visibility Compute creation failed: {}; "
            "using Chunk Indexed fallback",
            vk_result_to_string(pipeline_result));
        return;
    }
    update_hi_z_descriptors();
    SENTWIN_INFO(
        "GPU Hi-Z occlusion resources created: {} candidates per frame",
        kMaximumMeshletDrawCommands);
}

void VulkanModelDrawPass::update_hi_z_descriptors() {
    if (device_ == VK_NULL_HANDLE ||
        occlusion_descriptor_pool_ == VK_NULL_HANDLE ||
        !scene_hiz_ || !game_hiz_)
        return;
    const VkDeviceSize candidate_range =
        sizeof(GpuOcclusionCandidate) *
        kMaximumMeshletDrawCommands;
    const VkDeviceSize indirect_range =
        sizeof(VkDrawIndexedIndirectCommand) *
        kMaximumMeshletDrawCommands;
    const VkDeviceSize history_range =
        sizeof(uint32_t) * 2 *
        kMaximumMeshletDrawCommands;
    const VkDeviceSize instance_range =
        sizeof(GpuInstanceData) * kMaximumGpuInstances;
    const VkDeviceSize output_range =
        sizeof(uint32_t) * kMaximumMeshletDrawCommands;
    for (size_t index = 0;
         index < scene_occlusion_descriptor_sets_.size();
         ++index) {
        for (uint32_t view = 0; view < 2; ++view) {
            const VkDescriptorSet set = view == 0
                ? scene_occlusion_descriptor_sets_[index]
                : game_occlusion_descriptor_sets_[index];
            const VulkanHiZPyramid& hiz =
                view == 0 ? *scene_hiz_ : *game_hiz_;
            VkDescriptorImageInfo image{
                hiz.sampler(), hiz.image_view(),
                VK_IMAGE_LAYOUT_GENERAL};
            VkDescriptorBufferInfo candidates{
                occlusion_candidate_buffers_[index],
                0,
                candidate_range};
            VkDescriptorBufferInfo indirect{
                indirect_buffers_[index], 0, indirect_range};
            VkDescriptorBufferInfo visibility{
                occlusion_visibility_buffers_[index],
                view == 0 ? 0 : history_range,
                history_range};
            VkDescriptorBufferInfo instances{
                instance_buffers_[index], 0, instance_range};
            VkDescriptorBufferInfo counts{
                occlusion_count_buffers_[index],
                view == 0 ? 0 : output_range,
                output_range};
            VkDescriptorBufferInfo masks{
                occlusion_mask_buffers_[index],
                view == 0 ? 0 : output_range,
                output_range};
            std::array<VkWriteDescriptorSet, 7> writes{};
            writes[0] = {
                VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                nullptr, set, 0, 0, 1,
                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                &image, nullptr, nullptr};
            writes[1] = {
                VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                nullptr, set, 1, 0, 1,
                VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                nullptr, &candidates, nullptr};
            writes[2] = {
                VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                nullptr, set, 2, 0, 1,
                VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                nullptr, &indirect, nullptr};
            writes[3] = {
                VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                nullptr, set, 3, 0, 1,
                VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                nullptr, &visibility, nullptr};
            writes[4] = {
                VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                nullptr, set, 4, 0, 1,
                VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                nullptr, &instances, nullptr};
            writes[5] = {
                VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                nullptr, set, 5, 0, 1,
                VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                nullptr, &counts, nullptr};
            writes[6] = {
                VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                nullptr, set, 6, 0, 1,
                VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                nullptr, &masks, nullptr};
            vkUpdateDescriptorSets(
                device_,
                static_cast<uint32_t>(writes.size()),
                writes.data(),
                0,
                nullptr);
        }
    }
}

bool VulkanModelDrawPass::reset_hi_z_confirmation(
    VkCommandBuffer command_buffer,
    uint32_t image_index,
    bool scene_view) const {
    if (command_buffer == VK_NULL_HANDLE ||
        image_index >= occlusion_visibility_buffers_.size() ||
        occlusion_visibility_buffers_[image_index] == VK_NULL_HANDLE)
        return false;
    constexpr VkDeviceSize history_bytes =
        sizeof(uint32_t) * 2 *
        kMaximumMeshletDrawCommands;
    const VkDeviceSize history_offset =
        scene_view ? 0 : history_bytes;
    vkCmdFillBuffer(
        command_buffer,
        occlusion_visibility_buffers_[image_index],
        history_offset,
        history_bytes,
        0);
    VkMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask =
        VK_ACCESS_SHADER_READ_BIT |
        VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(
        command_buffer,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0, 1, &barrier, 0, nullptr, 0, nullptr);
    return true;
}

bool VulkanModelDrawPass::occlusion_resources_valid(
    uint32_t image_index,
    bool scene_view) const {
    const auto& descriptor_sets = scene_view
        ? scene_occlusion_descriptor_sets_
        : game_occlusion_descriptor_sets_;
    return occlusion_pipeline_ != VK_NULL_HANDLE &&
        occlusion_pipeline_layout_ != VK_NULL_HANDLE &&
        image_index < descriptor_sets.size() &&
        descriptor_sets[image_index] != VK_NULL_HANDLE &&
        image_index < occlusion_candidate_mapped_.size() &&
        occlusion_candidate_mapped_[image_index] != nullptr &&
        image_index < occlusion_visibility_buffers_.size() &&
        occlusion_visibility_buffers_[image_index] != VK_NULL_HANDLE &&
        image_index < indirect_buffers_.size() &&
        indirect_buffers_[image_index] != VK_NULL_HANDLE &&
        image_index < indirect_buffers_mapped_.size() &&
        indirect_buffers_mapped_[image_index] != nullptr &&
        image_index < occlusion_count_buffers_.size() &&
        occlusion_count_buffers_[image_index] != VK_NULL_HANDLE &&
        image_index < occlusion_mask_buffers_.size() &&
        occlusion_mask_buffers_[image_index] != VK_NULL_HANDLE;
}

void VulkanModelDrawPass::cleanup_occlusion_resources() {
    if (device_ == VK_NULL_HANDLE) return;
    if (occlusion_pipeline_ != VK_NULL_HANDLE)
        vkDestroyPipeline(device_, occlusion_pipeline_, nullptr);
    if (cull_timestamp_query_pool_ != VK_NULL_HANDLE)
        vkDestroyQueryPool(
            device_, cull_timestamp_query_pool_, nullptr);
    if (occlusion_pipeline_layout_ != VK_NULL_HANDLE)
        vkDestroyPipelineLayout(
            device_, occlusion_pipeline_layout_, nullptr);
    if (occlusion_descriptor_pool_ != VK_NULL_HANDLE)
        vkDestroyDescriptorPool(
            device_, occlusion_descriptor_pool_, nullptr);
    if (occlusion_descriptor_layout_ != VK_NULL_HANDLE)
        vkDestroyDescriptorSetLayout(
            device_, occlusion_descriptor_layout_, nullptr);
    for (size_t index = 0;
         index < occlusion_candidate_buffers_.size();
         ++index) {
        if (index < occlusion_candidate_mapped_.size() &&
            occlusion_candidate_mapped_[index] != nullptr)
            vkUnmapMemory(
                device_, occlusion_candidate_memories_[index]);
        if (occlusion_candidate_buffers_[index] != VK_NULL_HANDLE)
            vkDestroyBuffer(
                device_, occlusion_candidate_buffers_[index], nullptr);
        if (occlusion_candidate_memories_[index] != VK_NULL_HANDLE)
            vkFreeMemory(
                device_, occlusion_candidate_memories_[index], nullptr);
        if (occlusion_visibility_buffers_[index] != VK_NULL_HANDLE)
            vkDestroyBuffer(
                device_, occlusion_visibility_buffers_[index], nullptr);
        if (occlusion_visibility_memories_[index] != VK_NULL_HANDLE)
            vkFreeMemory(
                device_, occlusion_visibility_memories_[index], nullptr);
        if (index < occlusion_count_mapped_.size() &&
            occlusion_count_mapped_[index] != nullptr)
            vkUnmapMemory(
                device_, occlusion_count_memories_[index]);
        if (index < occlusion_count_buffers_.size() &&
            occlusion_count_buffers_[index] != VK_NULL_HANDLE)
            vkDestroyBuffer(
                device_, occlusion_count_buffers_[index], nullptr);
        if (index < occlusion_count_memories_.size() &&
            occlusion_count_memories_[index] != VK_NULL_HANDLE)
            vkFreeMemory(
                device_, occlusion_count_memories_[index], nullptr);
        if (index < occlusion_mask_buffers_.size() &&
            occlusion_mask_buffers_[index] != VK_NULL_HANDLE)
            vkDestroyBuffer(
                device_, occlusion_mask_buffers_[index], nullptr);
        if (index < occlusion_mask_memories_.size() &&
            occlusion_mask_memories_[index] != VK_NULL_HANDLE)
            vkFreeMemory(
                device_, occlusion_mask_memories_[index], nullptr);
    }
    occlusion_candidate_buffers_.clear();
    occlusion_candidate_memories_.clear();
    occlusion_candidate_mapped_.clear();
    occlusion_visibility_buffers_.clear();
    occlusion_visibility_memories_.clear();
    occlusion_count_buffers_.clear();
    occlusion_count_memories_.clear();
    occlusion_count_mapped_.clear();
    occlusion_mask_buffers_.clear();
    occlusion_mask_memories_.clear();
    scene_cull_readback_batches_.clear();
    game_cull_readback_batches_.clear();
    scene_occlusion_descriptor_sets_.clear();
    game_occlusion_descriptor_sets_.clear();
    occlusion_pipeline_ = VK_NULL_HANDLE;
    cull_timestamp_query_pool_ = VK_NULL_HANDLE;
    scene_cull_timestamp_pending_.clear();
    game_cull_timestamp_pending_.clear();
    scene_previous_hi_z_enabled_.clear();
    game_previous_hi_z_enabled_.clear();
    occlusion_pipeline_layout_ = VK_NULL_HANDLE;
    occlusion_descriptor_pool_ = VK_NULL_HANDLE;
    occlusion_descriptor_layout_ = VK_NULL_HANDLE;
}

void VulkanModelDrawPass::begin_frame(uint32_t image_index) {
    if (image_index != UINT32_MAX) {
        instance_updates_.begin_writable_slot(image_index);
        indirect_updates_.begin_writable_slot(image_index);
    }
    ++frame_serial_;
    instance_write_cursor_ = 0;
    indirect_write_cursor_ = 0;
    occlusion_candidate_cursor_ = 0;
    frame_statistics_ = {};
}

void VulkanModelDrawPass::record_primitive_draw(
    std::string mesh_uuid,
    bool scene_view) {
    ++frame_statistics_.primitive_draws;
    if (scene_view) ++frame_statistics_.scene_view_draws;
    else ++frame_statistics_.game_view_draws;
    ++frame_statistics_.mesh_submissions[
        mesh_uuid.empty() ? "primitive:unknown" : std::move(mesh_uuid)];
}

void VulkanModelDrawPass::record_selection_highlight_draw() {
    ++frame_statistics_.selection_highlight_draws;
    ++frame_statistics_.scene_view_draws;
    ++frame_statistics_.mesh_submissions["editor:selection-highlight"];
}

void VulkanModelDrawPass::record_draw(
    bool scene_view,
    const std::string& mesh_uuid,
    bool legacy,
    bool chunk_indexed,
    bool meshlet_indirect,
    bool fallback,
    uint32_t draw_count) {
    if (legacy) frame_statistics_.legacy_model_draws += draw_count;
    if (chunk_indexed)
        frame_statistics_.chunk_indexed_draws += draw_count;
    if (meshlet_indirect)
        frame_statistics_.meshlet_indirect_draws += draw_count;
    if (fallback) frame_statistics_.fallback_draws += draw_count;
    if (scene_view) frame_statistics_.scene_view_draws += draw_count;
    else frame_statistics_.game_view_draws += draw_count;
    frame_statistics_.mesh_submissions[
        mesh_uuid.empty() ? "mesh:unknown" : mesh_uuid] += draw_count;
}

void VulkanModelDrawPass::accumulate(
    DrawCallStatistics& destination,
    const DrawCallStatistics& source) {
    destination.primitive_draws += source.primitive_draws;
    destination.legacy_model_draws += source.legacy_model_draws;
    destination.chunk_indexed_draws += source.chunk_indexed_draws;
    destination.meshlet_indirect_draws +=
        source.meshlet_indirect_draws;
    destination.fallback_draws += source.fallback_draws;
    destination.selection_highlight_draws +=
        source.selection_highlight_draws;
    destination.scene_view_draws += source.scene_view_draws;
    destination.game_view_draws += source.game_view_draws;
    destination.draw_batches += source.draw_batches;
    destination.instances += source.instances;
    destination.material_switches += source.material_switches;
    destination.pipeline_switches += source.pipeline_switches;
    destination.visible_meshlets += source.visible_meshlets;
    destination.indirect_commands += source.indirect_commands;
    destination.indirect_count += source.indirect_count;
    destination.indirect_batches += source.indirect_batches;
    destination.indexed_indirect_commands +=
        source.indexed_indirect_commands;
    destination.indexed_indirect_batches +=
        source.indexed_indirect_batches;
    destination.draw_batch_cache_hits +=
        source.draw_batch_cache_hits;
    destination.draw_batch_cache_misses +=
        source.draw_batch_cache_misses;
    destination.draw_batch_build_ms +=
        source.draw_batch_build_ms;
    destination.static_batch_build_ms +=
        source.static_batch_build_ms;
    destination.dynamic_instance_update_ms +=
        source.dynamic_instance_update_ms;
    destination.cpu_visibility_ms += source.cpu_visibility_ms;
    destination.gpu_cull_dispatch_ms +=
        source.gpu_cull_dispatch_ms;
    destination.indirect_compact_ms +=
        source.indirect_compact_ms;
    destination.draw_submit_ms += source.draw_submit_ms;
    destination.depth_pyramid_build_ms +=
        source.depth_pyramid_build_ms;
    destination.hi_z_total_cost_ms += source.hi_z_total_cost_ms;
    destination.hi_z_candidates += source.hi_z_candidates;
    destination.hi_z_visible += source.hi_z_visible;
    destination.hi_z_occluded += source.hi_z_occluded;
    for (const auto& [uuid, count] : source.mesh_submissions)
        destination.mesh_submissions[uuid] += count;
}

void VulkanModelDrawPass::finish_frame() {
    if (!Log::render_statistics_enabled()) return;
    accumulate(window_statistics_, frame_statistics_);
    if (++statistics_frame_count_ < 120) return;
    const double divisor =
        static_cast<double>(statistics_frame_count_);
    SENTWIN_INFO(
        "Draw Call Classification [{} frames]: Total={:.2f}/frame "
        "PrimitiveDraw={:.2f} LegacyModelDraw={:.2f} "
        "ChunkIndexedDraw={:.2f} MeshletIndirectDraw={:.2f} "
        "FallbackDraw={:.2f} SelectionHighlightDraw={:.2f} "
        "SceneViewDraw={:.2f} GameViewDraw={:.2f} "
        "DrawBatch={:.2f} Instance={:.2f} "
        "MaterialSwitch={:.2f} PipelineSwitch={:.2f} "
        "VisibleMeshlet={:.2f} IndirectCommand={:.2f} "
        "IndirectCount={:.2f} IndirectBatch={:.2f} "
        "ChunkIndirectCommand={:.2f} "
        "ChunkIndirectBatch={:.2f} DrawBatchCacheHit={:.2f} "
        "DrawBatchCacheMiss={:.2f} DrawBatchBuildMs={:.3f} "
        "StaticBuildMs={:.3f} DynamicInstanceUpdateMs={:.3f} "
        "CPUVisibilityMs={:.3f} OcclusionComputeMs={:.3f} "
        "IndirectCompactMs={:.3f} DrawSubmitMs={:.3f} "
        "DepthPyramidBuildMs={:.3f} "
        "HiZTotalCostMs={:.3f} HiZCandidates={:.2f} "
        "HiZVisible={:.2f} HiZOccluded={:.2f} "
        "HiZOcclusionRatio={:.3f}",
        statistics_frame_count_,
        window_statistics_.primary_draws() / divisor,
        window_statistics_.primitive_draws / divisor,
        window_statistics_.legacy_model_draws / divisor,
        window_statistics_.chunk_indexed_draws / divisor,
        window_statistics_.meshlet_indirect_draws / divisor,
        window_statistics_.fallback_draws / divisor,
        window_statistics_.selection_highlight_draws / divisor,
        window_statistics_.scene_view_draws / divisor,
        window_statistics_.game_view_draws / divisor,
        window_statistics_.draw_batches / divisor,
        window_statistics_.instances / divisor,
        window_statistics_.material_switches / divisor,
        window_statistics_.pipeline_switches / divisor,
        window_statistics_.visible_meshlets / divisor,
        window_statistics_.indirect_commands / divisor,
        window_statistics_.indirect_count / divisor,
        window_statistics_.indirect_batches / divisor,
        window_statistics_.indexed_indirect_commands / divisor,
        window_statistics_.indexed_indirect_batches / divisor,
        window_statistics_.draw_batch_cache_hits / divisor,
        window_statistics_.draw_batch_cache_misses / divisor,
        window_statistics_.draw_batch_build_ms / divisor,
        window_statistics_.static_batch_build_ms / divisor,
        window_statistics_.dynamic_instance_update_ms / divisor,
        window_statistics_.cpu_visibility_ms / divisor,
        window_statistics_.gpu_cull_dispatch_ms / divisor,
        window_statistics_.indirect_compact_ms / divisor,
        window_statistics_.draw_submit_ms / divisor,
        window_statistics_.depth_pyramid_build_ms / divisor,
        window_statistics_.hi_z_total_cost_ms / divisor,
        window_statistics_.hi_z_candidates / divisor,
        window_statistics_.hi_z_visible / divisor,
        window_statistics_.hi_z_occluded / divisor,
        window_statistics_.hi_z_candidates > 0
            ? static_cast<double>(
                window_statistics_.hi_z_occluded) /
                window_statistics_.hi_z_candidates
            : 0.0);
    if (window_statistics_.primary_draws() / divisor > 1000.0) {
        std::vector<std::pair<std::string, uint64_t>> ranked(
            window_statistics_.mesh_submissions.begin(),
            window_statistics_.mesh_submissions.end());
        std::sort(
            ranked.begin(), ranked.end(),
            [](const auto& left, const auto& right) {
                return left.second > right.second;
            });
        const size_t count = std::min<size_t>(10, ranked.size());
        for (size_t index = 0; index < count; ++index) {
            SENTWIN_TRACE(
                "Draw Call Top Mesh [{}]: uuid='{}' "
                "submissions={:.2f}/frame total={}",
                index + 1,
                ranked[index].first,
                ranked[index].second / divisor,
                ranked[index].second);
        }
    }
    window_statistics_ = {};
    statistics_frame_count_ = 0;
}

uint32_t VulkanModelDrawPass::submit_indirect_batch(
    VkCommandBuffer command_buffer,
    VkBuffer indirect_buffer,
    VkDeviceSize indirect_offset,
    uint32_t command_count,
    VkBuffer count_buffer,
    VkDeviceSize count_offset) {
    if (command_count == 0) return 0;
    fd::count(fd::Counter::ModelIndirectCommands, command_count);
    if (multi_draw_indirect_enabled_ &&
        draw_indirect_count_enabled_ &&
        count_buffer != VK_NULL_HANDLE) {
        // Reserved for a compacted GPU-visible command count. Current
        // batches already have a CPU-known contiguous count.
        if (draw_indirect_count_uses_khr_) {
            fd::count(fd::Counter::ModelDrawCalls);
            draw_indexed_indirect_count_khr_(
                command_buffer,
                indirect_buffer,
                indirect_offset,
                count_buffer,
                count_offset,
                command_count,
                sizeof(VkDrawIndexedIndirectCommand));
        } else {
            fd::count(fd::Counter::ModelDrawCalls);
            vkCmdDrawIndexedIndirectCount(
                command_buffer,
                indirect_buffer,
                indirect_offset,
                count_buffer,
                count_offset,
                command_count,
                sizeof(VkDrawIndexedIndirectCommand));
        }
        return 1;
    }
    if (multi_draw_indirect_enabled_) {
        fd::count(fd::Counter::ModelDrawCalls);
        vkCmdDrawIndexedIndirect(
            command_buffer,
            indirect_buffer,
            indirect_offset,
            command_count,
            sizeof(VkDrawIndexedIndirectCommand));
        return 1;
    }
    for (uint32_t command_index = 0;
         command_index < command_count;
         ++command_index) {
        fd::count(fd::Counter::ModelDrawCalls);
        vkCmdDrawIndexedIndirect(
            command_buffer,
            indirect_buffer,
            indirect_offset +
                command_index *
                    sizeof(VkDrawIndexedIndirectCommand),
            1,
            sizeof(VkDrawIndexedIndirectCommand));
    }
    return command_count;
}

bool VulkanModelDrawPass::bind_compatibility_instance_buffer(
    VkCommandBuffer command_buffer,
    uint32_t image_index) const {
    const bool valid =
        command_buffer != VK_NULL_HANDLE &&
        image_index < instance_buffers_.size() &&
        image_index < instance_buffers_mapped_.size() &&
        instance_buffers_[image_index] != VK_NULL_HANDLE &&
        instance_buffers_mapped_[image_index] != nullptr;
    if (!valid) {
        if (!missing_instance_binding_logged_) {
            SENTWIN_ERROR(
                "Draw validation rejected: Mesh Pipeline requires "
                "Vertex Binding 1, but no valid Instance Buffer exists "
                "for frame {}",
                image_index);
            missing_instance_binding_logged_ = true;
        }
        return false;
    }
    const VkDeviceSize offset = 0;
    const VkBuffer buffer = instance_buffers_[image_index];
    fd::count(fd::Counter::ModelVertexBind);
    vkCmdBindVertexBuffers(
        command_buffer, 1, 1, &buffer, &offset);
    return true;
}

VulkanModelDrawPassResult VulkanModelDrawPass::execute(
    const VulkanModelDrawPassInput& input) {
    fd::Scope model_profile(input.scene_view ? fd::Stage::SceneModelRecord : fd::Stage::GameModelRecord);
    fd::count(input.scene_view ? fd::Counter::SceneModelPass : fd::Counter::GameModelPass);
    VulkanModelDrawPassResult result;
    if (!input.visible_draws || !input.texture_system ||
        !input.visibility_system || !input.hi_z ||
        input.command_buffer == VK_NULL_HANDLE)
        return result;

    const VisibleDrawList& visible_draws = *input.visible_draws;
    VkCommandBuffer command_buffer = input.command_buffer;
    const bool scene_view = input.scene_view;
    const uint32_t image_index = input.image_index;
    const VkBuffer instance_buffer =
        image_index < instance_buffers_.size()
        ? instance_buffers_[image_index] : VK_NULL_HANDLE;
    void* const instance_mapped =
        image_index < instance_buffers_mapped_.size()
        ? instance_buffers_mapped_[image_index] : nullptr;
    const VkBuffer indirect_buffer =
        image_index < indirect_buffers_.size()
        ? indirect_buffers_[image_index] : VK_NULL_HANDLE;
    void* const indirect_mapped =
        image_index < indirect_buffers_mapped_.size()
        ? indirect_buffers_mapped_[image_index] : nullptr;
    void* const occlusion_candidate_mapped =
        image_index < occlusion_candidate_mapped_.size()
        ? occlusion_candidate_mapped_[image_index] : nullptr;
    const auto& occlusion_sets = scene_view
        ? scene_occlusion_descriptor_sets_
        : game_occlusion_descriptor_sets_;
    const VkDescriptorSet occlusion_descriptor =
        image_index < occlusion_sets.size()
        ? occlusion_sets[image_index] : VK_NULL_HANDLE;
    const bool instance_resources_valid =
        instance_buffer != VK_NULL_HANDLE &&
        instance_mapped != nullptr;
    if (!instance_resources_valid) {
        bind_compatibility_instance_buffer(
            command_buffer, image_index);
        return result;
    }
    const bool indirect_resources_valid =
        indirect_buffer != VK_NULL_HANDLE &&
        indirect_mapped != nullptr;
    const bool hi_z_resources_valid =
        occlusion_resources_valid(image_index, scene_view);
    const bool gpu_meshlet_compute_available =
        !input.diagnostic_disable_meshlet &&
        instance_resources_valid &&
        indirect_resources_valid &&
        hi_z_resources_valid &&
        occlusion_pipeline_ != VK_NULL_HANDLE;
    auto& cull_timestamp_pending = scene_view
        ? scene_cull_timestamp_pending_
        : game_cull_timestamp_pending_;
    const uint32_t cull_query_first =
        image_index * 12 + (scene_view ? 0 : 6);
    auto& previous_hi_z_enabled = scene_view
        ? scene_previous_hi_z_enabled_
        : game_previous_hi_z_enabled_;
    double previous_occlusion_ms = 0.0;
    double previous_compact_ms = 0.0;
    double previous_draw_ms = 0.0;
    bool previous_time_valid=false;
    if (cull_timestamp_query_pool_ != VK_NULL_HANDLE &&
        image_index < cull_timestamp_pending.size() &&
        cull_timestamp_pending[image_index]) {
        std::array<uint64_t, 10> timestamps{};
        if (vkGetQueryPoolResults(
                device_, cull_timestamp_query_pool_,
                cull_query_first, 5,
                sizeof(timestamps), timestamps.data(),
                sizeof(uint64_t)*2,
                VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WITH_AVAILABILITY_BIT) == VK_SUCCESS && timestamps[1] && timestamps[3] && timestamps[5] && timestamps[7] && timestamps[9]) {
            previous_occlusion_ms=gd::timestamp_milliseconds(timestamps[0],timestamps[2],timestamp_bits_,timestamp_period_nanoseconds_);
            previous_compact_ms=gd::timestamp_milliseconds(timestamps[2],timestamps[4],timestamp_bits_,timestamp_period_nanoseconds_);
            previous_draw_ms=gd::timestamp_milliseconds(timestamps[6],timestamps[8],timestamp_bits_,timestamp_period_nanoseconds_);
            previous_time_valid=previous_occlusion_ms>=0&&previous_compact_ms>=0&&previous_draw_ms>=0;
            frame_statistics_.gpu_cull_dispatch_ms +=
                previous_occlusion_ms;
            frame_statistics_.indirect_compact_ms +=
                previous_compact_ms;
            frame_statistics_.draw_submit_ms += previous_draw_ms;
        }
        cull_timestamp_pending[image_index] = false;
    }
    auto& cull_readback_batches = scene_view
        ? scene_cull_readback_batches_[image_index]
        : game_cull_readback_batches_[image_index];
    if (image_index < occlusion_count_mapped_.size() &&
        occlusion_count_mapped_[image_index] != nullptr) {
        const uint32_t* counts =
            static_cast<const uint32_t*>(
                occlusion_count_mapped_[image_index]) +
            (scene_view ? 0 : kMaximumMeshletDrawCommands);
        uint64_t previous_candidates = 0;
        uint64_t previous_visible = 0;
        for (const GpuCullReadbackBatch& batch :
             cull_readback_batches) {
            if (batch.count_offset >=
                kMaximumMeshletDrawCommands)
                continue;
            previous_candidates += batch.candidate_count;
            previous_visible += clamp_indirect_count(
                counts[batch.count_offset],
                batch.candidate_count);
        }
        input.visibility_system->record_meshlet_visible(
            previous_visible);
        input.visibility_system->record_meshlet_culled(
            previous_candidates - previous_visible);
        if (image_index < previous_hi_z_enabled.size() &&
            previous_hi_z_enabled[image_index] && previous_time_valid && input.hi_z->last_build_time_valid()) {
            const double hi_z_cost =
                input.hi_z->last_build_milliseconds() +
                previous_occlusion_ms + previous_compact_ms +
                previous_draw_ms;
            input.visibility_system->report_hi_z_performance(
                scene_view
                    ? VisibilityViewKind::Scene
                    : VisibilityViewKind::Game,
                previous_candidates,
                previous_visible,
                hi_z_cost);
            frame_statistics_.hi_z_candidates +=
                previous_candidates;
            frame_statistics_.hi_z_visible += previous_visible;
            frame_statistics_.hi_z_occluded +=
                previous_candidates - previous_visible;
            frame_statistics_.hi_z_total_cost_ms += hi_z_cost;
            frame_statistics_.depth_pyramid_build_ms +=
                input.hi_z->last_build_milliseconds();
        }
        frame_statistics_.indirect_count += previous_visible;
        result.indirect_count += previous_visible;
    }
    cull_readback_batches.clear();
    bool occlusion_enabled =
        input.occlusion_enabled && input.hi_z_result_valid &&
        instance_resources_valid &&
        hi_z_resources_valid;
    const bool occlusion_resource_invalid =
        input.occlusion_resource_invalid ||
        (input.occlusion_enabled && !occlusion_enabled);
    const glm::vec3& render_camera_position =
        input.camera_position;
    const glm::mat4& view_projection = input.view_projection;
    VulkanHiZPyramid& hiz = *input.hi_z;
    VkRenderPassBeginInfo render_pass_info =
        input.load_render_pass_info;
    const VkViewport& viewport = input.viewport;
    const VkRect2D& scissor = input.scissor;
    const VkDescriptorSet descriptor_set =
        input.camera_descriptor;
    VkPipeline bound_pipeline = input.graphics_pipeline;
    VkDescriptorSet bound_texture_descriptor =
        input.fallback_texture_descriptor;
    const VkDeviceSize instance_offset = 0;
    fd::count(fd::Counter::ModelVertexBind);
    vkCmdBindVertexBuffers(
        command_buffer, 1, 1,
        &instance_buffer, &instance_offset);

    DrawBatchLayoutCache& draw_batch_cache =
        scene_view
        ? scene_draw_batch_cache_
        : game_draw_batch_cache_;
    InstanceUpdateStatistics instance_statistics{frame_statistics_.dynamic_instance_update_ms};
    fd::Scope batch_profile(fd::Stage::BatchPreparation);
    // Camera and Hi-Z changes affect visibility, but not the layout of an
    // unchanged ordered draw list.  Rebuilding thousands of material/mesh
    // groups on every camera move stalls fragmented industrial models.
    uint64_t draw_batch_cache_key =
        visible_draws.draw_layout_signature;
    // Geometry/visibility topology is unchanged by an authored material edit.
    // Re-key only this view's derived material batch layout, not mesh residency.
    hash_combine(draw_batch_cache_key,input.material_publication_generation);
    hash_combine(
        draw_batch_cache_key,
        input.texture_system->binding_generation());
    for (VkPipeline pipeline : {input.graphics_pipeline, input.double_sided_pipeline,
             input.blend_pipeline, input.blend_double_sided_pipeline,
             input.mirrored_pipeline, input.blend_mirrored_pipeline})
        hash_combine(draw_batch_cache_key, reinterpret_cast<uintptr_t>(pipeline));
    hash_combine(draw_batch_cache_key, reinterpret_cast<uintptr_t>(input.pipeline_layout));
    bool draw_batch_cache_hit =
        draw_batch_cache.valid &&
        draw_batch_cache.key == draw_batch_cache_key &&
        draw_batch_cache.draw_to_batch.size() ==
            visible_draws.chunk_models.size() &&
        draw_batch_cache.draw_to_instance.size() ==
            visible_draws.chunk_models.size();
    if (draw_batch_cache_hit) {
        for (size_t batch_index :
             draw_batch_cache.draw_to_batch) {
            fd::count(fd::Counter::DrawLayoutCheck);
            if (batch_index >= draw_batch_cache.batches.size()) {
                draw_batch_cache_hit = false;
                break;
            }
        }
    }
    const bool reuse_instance_data =
        draw_batch_cache_hit &&
        draw_batch_cache.model_transform_generation ==
            visible_draws.model_transform_generation;
    fd::count(draw_batch_cache_hit ? fd::Counter::BatchHit : fd::Counter::BatchMiss);
    fd::Scope static_build_profile(fd::Stage::StaticBatchBuild, !draw_batch_cache_hit);
    fd::count(reuse_instance_data ? fd::Counter::InstanceReuse : fd::Counter::InstanceUpdate);
    const auto draw_batch_build_begin =
        std::chrono::steady_clock::now();
    auto& instance_batches = draw_batch_cache.batches;
    std::optional<std::unordered_map<
        ChunkGeometryInstanceBatchKey,
        size_t,
        ChunkGeometryInstanceBatchKeyHash>>
        instance_batch_lookup;
    std::optional<std::unordered_set<
        ChunkDrawItemKey,
        ChunkDrawItemKeyHash>> unique_draw_items;
    // Only used on static-layout misses (visibility, Active, sort, LOD, etc.).
    // Value-only scratch allows unchanged draw items to retain their matrices
    // and revision even when their batch/firstInstance mapping moves.
    std::unordered_map<ChunkDrawItemKey,
        std::pair<GpuInstanceData, uint64_t>, ChunkDrawItemKeyHash> previous_instances;
    std::vector<size_t> new_draw_to_batch;
    if (!draw_batch_cache_hit) {
        previous_instances.reserve(draw_batch_cache.draw_to_batch.size());
        for (const auto& batch : instance_batches) {
            assert(batch.draw_item_keys.size() == batch.instances.size());
            for (size_t i = 0; i < batch.instances.size(); ++i)
                previous_instances.emplace(batch.draw_item_keys[i],
                    std::make_pair(batch.instances[i], batch.instance_revisions[i]));
        }
        instance_batches.clear();
        draw_batch_cache.draw_to_instance.clear();
        draw_batch_cache.draw_to_instance.reserve(visible_draws.chunk_models.size());
        new_draw_to_batch.reserve(
            visible_draws.chunk_models.size());
        instance_batch_lookup.emplace();
        unique_draw_items.emplace();
        instance_batch_lookup->reserve(
            visible_draws.chunk_models.size());
        unique_draw_items->reserve(
            visible_draws.chunk_models.size());
    } else {
        for (ChunkInstanceBatch& batch : instance_batches) {
            fd::count(fd::Counter::CachedBatchTouch);
            batch.occlusion_first_command = 0;
            batch.occlusion_command_count = 0;
            batch.gpu_instance_first = 0;
            batch.gpu_instances_written = false;
        }
    }
    const auto dynamic_instance_update_begin =
        std::chrono::steady_clock::now();
    for (size_t draw_index = 0;
         draw_index < visible_draws.chunk_models.size();
         ++draw_index) {
        fd::count(fd::Counter::VisibleChunkVisit);
        const auto& draw =
            visible_draws.chunk_models[draw_index];
        const ModelInstance* instance = draw.instance;
        const std::shared_ptr<GpuMesh>& gpu_mesh = draw.gpu_mesh;
        const size_t chunk_index = draw.chunk;
        const size_t lod_level = draw.lod;
        if (scene_view) ++result.visible_chunks;
        if (input.mark_first_frame)
            input.mark_first_frame(instance);
        size_t batch_index = 0;
        if (draw_batch_cache_hit) {
            batch_index =
                draw_batch_cache.draw_to_batch[draw_index];
        } else {
            const ChunkDrawItemKey draw_item_key{
                draw.selection_id.game_object_id,
                draw.selection_id.model_node_index,
                reinterpret_cast<uintptr_t>(gpu_mesh.get()),
                chunk_index,
                lod_level,
            };
            const bool unique_item =
                unique_draw_items->insert(draw_item_key).second;
            assert(
                unique_item &&
                "A Chunk Draw Item was submitted more than once");
            if (!unique_item) {
                SENTWIN_ERROR(
                    "Duplicate Chunk Draw Item rejected: object='{}' "
                    "mesh='{}' chunk={} lod={}",
                    draw.game_object_id.value(),
                    gpu_mesh->source_handle().uuid,
                    chunk_index,
                    lod_level);
                continue;
            }
            const auto& chunk =
                gpu_mesh->chunks()[chunk_index];
            const auto* override = find_model_render_material_override(draw.embedded_materials,
                gpu_mesh->source_handle().uuid, chunk.submesh_index);
            const ModelInstanceMaterial& material =
                override ? *override->surface :
                    instance->material(draw.node_index,gpu_mesh->source_handle().uuid,chunk.submesh_index,chunk.material_ref);
            fd::count(fd::Counter::MaterialLookup);
            const bool effective_double_sided = material.double_sided;
            const bool mirrored = transform_reverses_winding(draw.transform);
            VkPipeline pipeline = input.graphics_pipeline;
            if (material.alpha_mode ==
                sentwin::assets::AlphaMode::Blend) {
                pipeline = effective_double_sided
                    ? input.blend_double_sided_pipeline
                    : input.blend_pipeline;
            } else if (effective_double_sided) {
                pipeline = input.double_sided_pipeline;
            }
            if (!effective_double_sided && mirrored) {
                pipeline = material.alpha_mode == sentwin::assets::AlphaMode::Blend
                    ? input.blend_mirrored_pipeline : input.mirrored_pipeline;
            }
            const ChunkGeometryInstanceBatchKey key{
                reinterpret_cast<uintptr_t>(gpu_mesh.get()),
                chunk_index,
                lod_level,
                reinterpret_cast<uintptr_t>(pipeline),
                override ? override->reference.uuid :
                    instance->material_source_uuid(draw.node_index,gpu_mesh->source_handle().uuid,chunk.submesh_index,chunk.material_ref),
                {
                    material.base_color_texture_ref.uuid,
                    material.normal_texture_ref.uuid,
                    material.metallic_texture_ref.uuid,
                    material.roughness_texture_ref.uuid,
                    material.occlusion_texture_ref.uuid,
                    material.emissive_texture_ref.uuid,
                },
                material.alpha_mode,
            };
            const auto [found, was_inserted] =
                instance_batch_lookup->emplace(
                    key, instance_batches.size());
            batch_index = found->second;
            new_draw_to_batch.push_back(batch_index);
            if (was_inserted) {
                VulkanTextureHandle texture_handle =
                    input.texture_system->request_material(
                        model_texture_demand(material));
                if (!texture_handle.valid())
                    texture_handle =
                        input.texture_system->fallback_handle();
                GpuInstanceData instance_template{
                    glm::mat4(1.0f),
                    glm::mat4(1.0f),
                    material.base_color,
                    glm::vec4(
                        material.metallic,
                        material.roughness,
                        material.alpha_cutoff,
                        model_material_flags(material, effective_double_sided)),
                };
                ChunkInstanceBatch static_batch;
                static_batch.mesh = gpu_mesh;
                static_batch.chunk = chunk_index;
                static_batch.lod = lod_level;
                static_batch.material_uuid = key.material_uuid;
                static_batch.alpha_mode = material.alpha_mode;
                static_batch.pipeline = pipeline;
                static_batch.texture_descriptor =
                    texture_handle.bindable_descriptor();
                static_batch.vertex_buffer =
                    chunk.vertex_range.buffer;
                static_batch.index_buffer =
                    chunk.index_range.buffer;
                static_batch.vertex_page =
                    chunk.vertex_range.page_id;
                static_batch.index_page =
                    chunk.index_range.page_id;
                static_batch.meshlet_count =
                    lod_level < chunk.lods.size()
                    ? static_cast<uint32_t>(
                        chunk.lods[lod_level].meshlets.size())
                    : 0;
                static_batch.instance_template =
                    instance_template;
                if (fd::state.active)
                    static_batch.diagnostic_textures =
                        std::make_unique<std::array<std::string, 6>>(key.texture_uuids);
                instance_batches.push_back(
                    std::move(static_batch));
            }
            instance_batches[batch_index].draw_item_keys.push_back(
                draw_item_key);
        }
        ChunkInstanceBatch& batch =
            instance_batches[batch_index];
        const auto& chunk =
            batch.mesh->chunks()[batch.chunk];
        batch.force_indexed_fallback =
            select_model_draw_path(
                !chunk.lods.empty() &&
                    batch.lod < chunk.lods.size() &&
                    !chunk.lods[batch.lod].meshlets.empty(),
                true,
                indirect_resources_valid,
                input.hi_z_requested,
                input.hi_z_result_valid) ==
                VulkanModelDrawPath::Indexed ||
            occlusion_resource_invalid;
        batch.force_indexed_fallback =
            batch.force_indexed_fallback ||
            !gpu_meshlet_compute_available ||
            // LOD0 is the exact source-geometry path.  Keep close-up
            // industrial surfaces out of Meshlet cone/Hi-Z rejection so a
            // conservative visibility error can never punch holes through
            // the model.
            batch.lod == 0;
        if (!reuse_instance_data) {
            fd::Scope instance_profile(fd::Stage::InstanceUpdate);
            if (!draw_batch_cache_hit) {
                draw_batch_cache.draw_to_instance.push_back(batch.instances.size());
                GpuInstanceData dynamic_instance = batch.instance_template;
                const auto previous = previous_instances.find(batch.draw_item_keys.back());
                const bool same_value = prepare_instance_value(dynamic_instance, draw.transform,
                    previous != previous_instances.end() ? &previous->second.first : nullptr);
                batch.instances.push_back(dynamic_instance);
                batch.instance_revisions.push_back(same_value
                    ? previous->second.second : instance_updates_.new_revision());
                fd::count(same_value ? fd::Counter::DynamicInstanceReused
                                     : fd::Counter::DynamicInstanceUpdated);
                fd::count(fd::Counter::InstanceCpuCopyBytes, sizeof(GpuInstanceData));
            } else {
                const size_t local = draw_batch_cache.draw_to_instance[draw_index];
                assert(local < batch.instances.size());
                if (update_instance_transform(batch.instances[local], draw.transform)) {
                    batch.instance_revisions[local] = instance_updates_.new_revision();
                    fd::count(fd::Counter::DynamicInstanceUpdated);
                    fd::count(fd::Counter::InstanceCpuCopyBytes, 2 * sizeof(glm::mat4));
                } else {
                    fd::count(fd::Counter::DynamicInstanceReused);
                }
            }
        } else {
            fd::count(fd::Counter::DynamicInstanceReused);
        }
    }
    if (!draw_batch_cache_hit) {
        draw_batch_cache.geometry_splits_valid = false;
        draw_batch_cache.indexed_splits_valid = false;
        std::unordered_map<ChunkIndexedBatchKey, size_t, ChunkIndexedBatchKeyHash> groups;
        std::unordered_set<VkDescriptorSet> descriptors;
        draw_batch_cache.indexed_groups.clear();
        draw_batch_cache.material_descriptors.clear();
        for (auto& batch : instance_batches) {
            const ChunkIndexedBatchKey key{
                reinterpret_cast<uintptr_t>(batch.pipeline),
                reinterpret_cast<uintptr_t>(batch.texture_descriptor),
                batch.vertex_page.value, batch.index_page.value, batch.lod,
                batch.material_uuid, batch.alpha_mode};
            auto [entry, added] = groups.emplace(key, draw_batch_cache.indexed_groups.size());
            batch.indexed_group = entry->second;
            if (added) draw_batch_cache.indexed_groups.push_back({
                batch.pipeline, batch.texture_descriptor, batch.vertex_buffer, batch.index_buffer,
                batch.vertex_page, batch.index_page, batch.lod, batch.material_uuid,
                batch.alpha_mode, batch.mesh->source_handle().uuid});
            if (added) draw_batch_cache.indexed_groups.back().diagnostic_raster_variant =
                static_cast<uint32_t>(batch.instance_template.material_factors.w) & 7u;
            if (descriptors.insert(batch.texture_descriptor).second)
                draw_batch_cache.material_descriptors.push_back(batch.texture_descriptor);
        }
        draw_batch_cache.key = draw_batch_cache_key;
        draw_batch_cache.draw_to_batch =
            std::move(new_draw_to_batch);
        draw_batch_cache.valid = true;
        ++frame_statistics_.draw_batch_cache_misses;
    } else {
        ++frame_statistics_.draw_batch_cache_hits;
    }
    draw_batch_cache.model_transform_generation =
        visible_draws.model_transform_generation;
    const auto draw_batch_build_end =
        std::chrono::steady_clock::now();
    static_build_profile.finish();
    // Lifetime usage still advances every frame, once per distinct descriptor
    // per view, even when no material data or descriptor needs rebuilding.
    for (VkDescriptorSet descriptor : draw_batch_cache.material_descriptors)
        input.texture_system->touch_descriptor(descriptor);
    batch_profile.finish();
    const double dynamic_update_ms =
        std::chrono::duration<double, std::milli>(
            draw_batch_build_end -
            dynamic_instance_update_begin).count();
    if (!draw_batch_cache_hit) {
        frame_statistics_.static_batch_build_ms +=
            std::chrono::duration<double, std::milli>(
                draw_batch_build_end -
                draw_batch_build_begin).count();
    }
    frame_statistics_.draw_batch_build_ms +=
        draw_batch_cache_hit
        ? dynamic_update_ms
        : std::chrono::duration<double, std::milli>(
            draw_batch_build_end -
            draw_batch_build_begin).count();
    fd::Scope guard_profile(fd::Stage::DrawGuardPreparation);
    frame_statistics_.draw_batches += instance_batches.size();
    for (const ChunkInstanceBatch& batch : instance_batches)
        frame_statistics_.instances += batch.instances.size();
    uint32_t meshlet_indirect_batches = 0;
    uint32_t unmergeable_indexed_batches = 0;
    uint32_t unmergeable_current_indexed_batches = 0;
    uint32_t indexed_group_count = 0, current_indexed_group_count = 0;
    for (auto& group : draw_batch_cache.indexed_groups) {
        group.guard_seen = false;
        group.guard_current_seen = false;
    }
    for (const ChunkInstanceBatch& batch : instance_batches) {
        fd::count(fd::Counter::GuardBatchVisit);
        const auto& chunk =
            batch.mesh->chunks()[batch.chunk];
        const bool meshlet_candidate =
            !batch.force_indexed_fallback &&
            batch.lod < chunk.lods.size() &&
            !chunk.lods[batch.lod].meshlets.empty();
        if (meshlet_candidate)
            ++meshlet_indirect_batches;
        if (!chunk.vertex_range.valid() ||
            !chunk.index_range.valid()) {
            ++unmergeable_indexed_batches;
            if (!meshlet_candidate)
                ++unmergeable_current_indexed_batches;
            continue;
        }
        auto& group = draw_batch_cache.indexed_groups[batch.indexed_group];
        if (!group.guard_seen) { group.guard_seen = true; ++indexed_group_count; }
        if (!meshlet_candidate && !group.guard_current_seen) {
            group.guard_current_seen = true; ++current_indexed_group_count;
        }
    }
    uint32_t legacy_draw_calls = 0;
    for (const auto& legacy : visible_draws.legacy_models) {
        if (legacy.gpu_mesh) {
            legacy_draw_calls += static_cast<uint32_t>(
                legacy.gpu_mesh->submeshes().size());
        }
    }
    const uint32_t indexed_chunk_batches =
        indexed_group_count +
        unmergeable_indexed_batches;
    const uint32_t current_indexed_chunk_batches =
        current_indexed_group_count +
        unmergeable_current_indexed_batches;
    const uint32_t estimated_draw_calls =
        meshlet_indirect_batches +
        current_indexed_chunk_batches +
        legacy_draw_calls;
    const uint32_t fallback_draw_calls =
        indexed_chunk_batches + legacy_draw_calls;
    const LargeModelDrawGuardDecision draw_guard =
        evaluate_large_model_draw_guard(
            estimated_draw_calls,
            meshlet_indirect_batches,
            indexed_chunk_batches);
    if (draw_guard.fallback_to_chunk_indexed) {
        for (ChunkInstanceBatch& batch : instance_batches)
            batch.force_indexed_fallback = true;
        occlusion_enabled = false;
        constexpr uint64_t kDrawGuardWarningInterval = 300;
        if (last_draw_guard_warning_frame_ == 0 ||
            frame_serial_ - last_draw_guard_warning_frame_ >=
                kDrawGuardWarningInterval) {
            last_draw_guard_warning_frame_ = frame_serial_;
            SENTWIN_WARN(
                "Large Model Draw Guard: estimatedDraws={} "
                "reason='{}' fallbackDraws={} "
                "meshletBatches={} indexedChunkBatches={}",
                estimated_draw_calls,
                draw_guard.reason ==
                        LargeModelDrawGuardReason::
                            EstimatedDrawLimit
                    ? "estimated Vulkan Draw Call exceeds 1000"
                    : "Meshlet indirect batch inflation",
                fallback_draw_calls,
                meshlet_indirect_batches,
                indexed_chunk_batches);
        }
    }
    guard_profile.finish();
    fd::Scope cull_profile(fd::Stage::CullCommandRecord);
    const auto gpu_marker = [&](fd::GpuPass scene, fd::GpuPass game, bool end,bool executed=true) {
        if (input.gpu_pass) input.gpu_pass(scene_view ? scene : game, end,executed);
    };
    const bool prepare_cull = needs_meshlet_cull_preparation(
        gpu_meshlet_compute_available, instance_batches.size(), meshlet_indirect_batches,
        draw_guard.fallback_to_chunk_indexed, input.diagnostic_keep_empty_cull);
    result.gpu_work_recorded=prepare_cull;
    fd::count(prepare_cull ? fd::Counter::CullPrepareExecuted : fd::Counter::CullPrepareSkipped);
    if (prepare_cull) {
        gpu_marker(fd::GpuPass::SceneCull, fd::GpuPass::GameCull, false);
        vkCmdEndRenderPass(command_buffer);
        VkMemoryBarrier indirect_to_transfer{};
        indirect_to_transfer.sType =
            VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        indirect_to_transfer.srcAccessMask =
            VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
        indirect_to_transfer.dstAccessMask =
            VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(
            command_buffer,
            VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            0, 1, &indirect_to_transfer,
            0, nullptr, 0, nullptr);
        if(cull_timestamp_query_pool_)vkCmdResetQueryPool(
            command_buffer, cull_timestamp_query_pool_,
            cull_query_first, 5);
        if(cull_timestamp_query_pool_)vkCmdWriteTimestamp(
            command_buffer,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            cull_timestamp_query_pool_,
            cull_query_first);
        const VkDeviceSize output_range =
            sizeof(uint32_t) * kMaximumMeshletDrawCommands;
        const VkDeviceSize output_offset =
            scene_view ? 0 : output_range;
        vkCmdFillBuffer(
            command_buffer,
            occlusion_count_buffers_[image_index],
            output_offset, output_range, 0);
        vkCmdFillBuffer(
            command_buffer,
            occlusion_mask_buffers_[image_index],
            output_offset, output_range, 0);
        // Do not clear the shared indirect buffer here. Meshlet commands are
        // overwritten by the compaction compute shader and their count buffer
        // limits consumption to the commands produced this frame. Chunk
        // fallback commands are written through the persistently mapped host
        // pointer while this command buffer is recorded; a GPU-side whole
        // buffer clear would execute later and erase those commands before
        // vkCmdDrawIndexedIndirect consumes them.
        VkMemoryBarrier reset_barrier{};
        reset_barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        reset_barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        reset_barrier.dstAccessMask =
            VK_ACCESS_SHADER_READ_BIT |
            VK_ACCESS_SHADER_WRITE_BIT;
        vkCmdPipelineBarrier(
            command_buffer,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            0, 1, &reset_barrier, 0, nullptr, 0, nullptr);
        VkMemoryBarrier host_barrier{};
        host_barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        host_barrier.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT;
        host_barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(
            command_buffer, VK_PIPELINE_STAGE_HOST_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
            1, &host_barrier, 0, nullptr, 0, nullptr);
        fd::count(fd::Counter::ModelPipelineBind);
        vkCmdBindPipeline(
            command_buffer, VK_PIPELINE_BIND_POINT_COMPUTE,
            occlusion_pipeline_);
        const VkDescriptorSet occlusion_set =
            occlusion_descriptor;
        fd::count(fd::Counter::ModelDescriptorBind);
        vkCmdBindDescriptorSets(
            command_buffer, VK_PIPELINE_BIND_POINT_COMPUTE,
            occlusion_pipeline_layout_, 0, 1, &occlusion_set,
            0, nullptr);
        uint32_t simulated_instance_cursor = instance_write_cursor_;
        const uint32_t view_candidate_first =
            occlusion_candidate_cursor_;
        auto* candidates = static_cast<GpuOcclusionCandidate*>(
            occlusion_candidate_mapped);
        const auto cpu_visibility_begin =
            std::chrono::steady_clock::now();
        const uint32_t gpu_command_first = indirect_write_cursor_;
        for (ChunkInstanceBatch& batch : instance_batches) {
            const uint32_t available =
                kMaximumGpuInstances - simulated_instance_cursor;
            fd::count(fd::Counter::CullBatchVisit);
            const uint32_t instance_count = std::min<uint32_t>(
                available,
                static_cast<uint32_t>(batch.instances.size()));
            if (instance_count == 0) continue;
            {
                fd::Scope instance_copy_profile(fd::Stage::InstanceUpdate);
                const size_t bytes = instance_updates_.write<GpuInstanceData>(
                    image_index, simulated_instance_cursor,
                    std::span<const GpuInstanceData>(batch.instances.data(), instance_count),
                    std::span<const uint64_t>(batch.instance_revisions.data(), instance_count),
                    static_cast<GpuInstanceData*>(instance_mapped));
                fd::count(fd::Counter::InstanceUploadBytes, bytes);
                fd::count(fd::Counter::InstanceCpuCopyBytes, bytes);
            }
            batch.gpu_instance_first =
                simulated_instance_cursor;
            batch.gpu_instances_written = true;
            if (batch.force_indexed_fallback) {
                simulated_instance_cursor += instance_count;
                continue;
            }
            const auto& chunk = batch.mesh->chunks()[batch.chunk];
            if (batch.lod >= chunk.lods.size() ||
                chunk.lods[batch.lod].meshlets.empty()) {
                simulated_instance_cursor += instance_count;
                continue;
            }
            std::string meshlet_range_error;
            if (!input.visibility_system->validate_meshlet_ranges(
                    *batch.mesh,
                    batch.chunk,
                    batch.lod,
                    &meshlet_range_error)) {
                batch.force_indexed_fallback = true;
                SENTWIN_WARN(
                    "Meshlet visibility fallback: mesh='{}' chunk={} "
                    "lod={} reason='{}'",
                    batch.mesh->name(), batch.chunk, batch.lod,
                    meshlet_range_error);
                simulated_instance_cursor += instance_count;
                continue;
            }
            const auto& meshlets = chunk.lods[batch.lod].meshlets;
            const uint32_t candidate_first = occlusion_candidate_cursor_;
            const uint32_t command_first = indirect_write_cursor_;
            const uint32_t candidate_capacity =
                kMaximumMeshletDrawCommands -
                occlusion_candidate_cursor_;
            const uint32_t command_capacity =
                kMaximumMeshletDrawCommands - indirect_write_cursor_;
            if (meshlets.size() > candidate_capacity ||
                meshlets.size() > command_capacity) {
                batch.force_indexed_fallback = true;
                simulated_instance_cursor += instance_count;
                continue;
            }
            const bool double_sided =
                batch.pipeline == input.double_sided_pipeline ||
                batch.pipeline == input.blend_double_sided_pipeline;
            for (size_t meshlet_index = 0;
                 meshlet_index < meshlets.size();
                 ++meshlet_index) {
                const auto& meshlet = meshlets[meshlet_index];
                uint64_t meshlet_key = std::hash<std::string>{}(
                    batch.mesh->source_handle().uuid);
                hash_combine(meshlet_key, batch.chunk);
                hash_combine(meshlet_key, batch.lod);
                hash_combine(meshlet_key, meshlet_index);
                const uint32_t stable_key =
                    static_cast<uint32_t>(
                        meshlet_key ^ (meshlet_key >> 32)) | 1u;
                candidates[occlusion_candidate_cursor_++] = {
                    glm::vec4(meshlet.center, meshlet.radius),
                    glm::vec4(
                        meshlet.cone_apex,
                        meshlet.cone_cutoff),
                    glm::vec4(
                        meshlet.cone_axis,
                        double_sided ? 1.0f : 0.0f),
                    glm::uvec4(
                        meshlet.index_count,
                        instance_count,
                        meshlet.first_index,
                        0),
                    glm::uvec4(
                        simulated_instance_cursor,
                        stable_key,
                        command_first,
                        static_cast<uint32_t>(meshlet_index)),
                };
                ++indirect_write_cursor_;
            }
            const uint32_t candidate_count =
                occlusion_candidate_cursor_ - candidate_first;
            if (candidate_count > 0) {
                batch.occlusion_first_command = command_first;
                batch.occlusion_command_count = candidate_count;
                cull_readback_batches.push_back({
                    command_first,
                    candidate_count,
                });
            }
            simulated_instance_cursor += instance_count;
        }
        const uint32_t view_candidate_count =
            occlusion_candidate_cursor_ - view_candidate_first;
        if (view_candidate_count > 0) {
            // Compute owns these command entries until this image's fence
            // completes. A future host write must not trust its old shadow.
            indirect_updates_.gpu_write(image_index, gpu_command_first,
                indirect_write_cursor_ - gpu_command_first);
            OcclusionPushConstants constants{
                view_projection,
                glm::uvec4(
                    view_candidate_first,
                    0,
                    view_candidate_count,
                    hiz.mip_count()),
                glm::vec4(
                    input.extent.width,
                    input.extent.height,
                    0.0015f,
                    occlusion_enabled ? 1.0f : 0.0f),
                glm::vec4(render_camera_position, 1.0f),
            };
            vkCmdPushConstants(
                command_buffer, occlusion_pipeline_layout_,
                VK_SHADER_STAGE_COMPUTE_BIT, 0,
                sizeof(constants), &constants);
            gpu_marker(fd::GpuPass::SceneOcclusion, fd::GpuPass::GameOcclusion, false);
            fd::count(fd::Counter::GpuOcclusionCandidates, view_candidate_count);
            fd::count(fd::Counter::GpuOcclusionDispatch);
            vkCmdDispatch(
                command_buffer,
                (view_candidate_count + 63) / 64, 1, 1);
            gpu_marker(fd::GpuPass::SceneOcclusion, fd::GpuPass::GameOcclusion, true);
            VkMemoryBarrier visibility_to_compact{};
            visibility_to_compact.sType =
                VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            visibility_to_compact.srcAccessMask =
                VK_ACCESS_SHADER_WRITE_BIT;
            visibility_to_compact.dstAccessMask =
                VK_ACCESS_SHADER_READ_BIT |
                VK_ACCESS_SHADER_WRITE_BIT;
            vkCmdPipelineBarrier(
                command_buffer,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                0, 1, &visibility_to_compact,
                0, nullptr, 0, nullptr);
            if(cull_timestamp_query_pool_)vkCmdWriteTimestamp(
                command_buffer,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                cull_timestamp_query_pool_,
                cull_query_first + 1);
            constants.ranges.y = 1;
            gpu_marker(fd::GpuPass::SceneCompact, fd::GpuPass::GameCompact, false);
            fd::count(fd::Counter::GpuCompactDispatch);
            vkCmdPushConstants(
                command_buffer, occlusion_pipeline_layout_,
                VK_SHADER_STAGE_COMPUTE_BIT, 0,
                sizeof(constants), &constants);
            vkCmdDispatch(
                command_buffer,
                (view_candidate_count + 63) / 64, 1, 1);
            gpu_marker(fd::GpuPass::SceneCompact, fd::GpuPass::GameCompact, true);
        } else {
            if(cull_timestamp_query_pool_)vkCmdWriteTimestamp(
                command_buffer,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                cull_timestamp_query_pool_,
                cull_query_first + 1);
        }
        frame_statistics_.cpu_visibility_ms +=
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() -
                cpu_visibility_begin).count();
        if(cull_timestamp_query_pool_)vkCmdWriteTimestamp(
            command_buffer,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            cull_timestamp_query_pool_,
            cull_query_first + 2);
        cull_timestamp_pending[image_index] = cull_timestamp_query_pool_!=VK_NULL_HANDLE;
        if (image_index < previous_hi_z_enabled.size())
            previous_hi_z_enabled[image_index] =
                occlusion_enabled;
        VkMemoryBarrier indirect_barrier{};
        indirect_barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        indirect_barrier.srcAccessMask =
            VK_ACCESS_SHADER_WRITE_BIT |
            VK_ACCESS_HOST_WRITE_BIT;
        indirect_barrier.dstAccessMask =
            VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
        vkCmdPipelineBarrier(
            command_buffer,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                VK_PIPELINE_STAGE_HOST_BIT,
            VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT, 0,
            1, &indirect_barrier, 0, nullptr, 0, nullptr);

        render_pass_info.renderPass =
            input.load_render_pass_info.renderPass;
        render_pass_info.clearValueCount = 0;
        render_pass_info.pClearValues = nullptr;
        vkCmdBeginRenderPass(
            command_buffer, &render_pass_info,
            VK_SUBPASS_CONTENTS_INLINE);
        vkCmdSetViewport(command_buffer, 0, 1, &viewport);
        vkCmdSetScissor(command_buffer, 0, 1, &scissor);
        fd::count(fd::Counter::ModelPipelineBind);
        vkCmdBindPipeline(
            command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            input.graphics_pipeline);
        bound_pipeline = input.graphics_pipeline;
        fd::count(fd::Counter::ModelDescriptorBind);
        vkCmdBindDescriptorSets(
            command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            input.pipeline_layout, 0, 1, &descriptor_set, 0, nullptr);
        bound_texture_descriptor =
            input.fallback_texture_descriptor;
        fd::count(fd::Counter::ModelDescriptorBind);
        vkCmdBindDescriptorSets(
            command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            input.pipeline_layout, 1, 1, &bound_texture_descriptor,
            0, nullptr);
        fd::count(fd::Counter::ModelVertexBind);
        vkCmdBindVertexBuffers(
            command_buffer, 1, 1,
            &instance_buffer, &instance_offset);
        if(cull_timestamp_query_pool_)vkCmdWriteTimestamp(
            command_buffer,
            VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT,
            cull_timestamp_query_pool_,
            cull_query_first + 3);
        gpu_marker(fd::GpuPass::SceneCull, fd::GpuPass::GameCull, true);
    }

    cull_profile.finish();
    gpu_marker(fd::GpuPass::SceneGeometry, fd::GpuPass::GameGeometry, false);
    fd::Scope traversal_profile(fd::Stage::DrawTraversal);
    auto& indexed_fallback_batches = draw_batch_cache.indexed_groups;
    auto& prepared_commands = draw_batch_cache.indexed_commands;
    prepared_commands.begin(indexed_fallback_batches.size());
    std::array<uint64_t, 4> indexed_rejections{};
    ChunkSubmissionRegistry submitted_draw_items;
    uint32_t reserved_fallback_commands = 0;
    const auto path_name = [](ChunkSubmissionPath path) {
        switch (path) {
        case ChunkSubmissionPath::MeshletIndirect:
            return "MeshletIndirect";
        case ChunkSubmissionPath::ChunkIndexedIndirect:
            return "ChunkIndexedIndirect";
        case ChunkSubmissionPath::DirectFallback:
            return "DirectFallback";
        }
        return "Unknown";
    };
    const auto reserve_draw_items =
        [&](const ChunkInstanceBatch& batch,
            uint32_t count,
            ChunkSubmissionPath path) {
            const size_t key_count = std::min<size_t>(
                count, batch.draw_item_keys.size());
            for (size_t index = 0; index < key_count; ++index) {
                const ChunkSubmissionRecord* previous =
                    submitted_draw_items.find(
                        batch.draw_item_keys[index]);
                if (!previous) continue;
                SENTWIN_ERROR(
                    "Duplicate Chunk submission rejected before draw: "
                    "object='{}' mesh='{}' chunk={} requestedLod={} "
                    "requestedPath='{}' previousLod={} previousPath='{}'",
                    batch.draw_item_keys[index].game_object_id.value(),
                    batch.mesh->source_handle().uuid,
                    batch.chunk,
                    batch.lod,
                    path_name(path),
                    previous->lod,
                    path_name(previous->path));
                return false;
            }
            for (size_t index = 0; index < key_count; ++index) {
                const bool reserved = submitted_draw_items.reserve(
                    batch.draw_item_keys[index], batch.lod, path);
                assert(reserved);
            }
            return true;
        };
    const auto reserve_draw_item =
        [&](const ChunkDrawItemKey& key,
            const ChunkInstanceBatch& batch,
            ChunkSubmissionPath path) {
            const ChunkSubmissionRecord* previous =
                submitted_draw_items.find(key);
            if (previous) {
                SENTWIN_ERROR(
                    "Duplicate Chunk submission rejected before draw: "
                    "object='{}' mesh='{}' chunk={} requestedLod={} "
                    "requestedPath='{}' previousLod={} previousPath='{}'",
                    key.game_object_id.value(),
                    batch.mesh->source_handle().uuid,
                    batch.chunk,
                    batch.lod,
                    path_name(path),
                    previous->lod,
                    path_name(previous->path));
                return false;
            }
            return submitted_draw_items.reserve(
                key, batch.lod, path);
        };
    const auto queue_indexed_fallback =
        [&](const ChunkInstanceBatch& batch,
            uint32_t instance_count,
            uint32_t first_instance) {
            if (!indirect_resources_valid ||
                instance_count == 0 ||
                indirect_write_cursor_ +
                    reserved_fallback_commands >=
                    kMaximumMeshletDrawCommands) {
                if (fd::state.active) ++indexed_rejections[0];
                return false;
            }
            const auto& chunk =
                batch.mesh->chunks()[batch.chunk];
            if (!chunk.vertex_range.valid() ||
                !chunk.index_range.valid() ||
                chunk.vertex_range.buffer == VK_NULL_HANDLE ||
                chunk.index_range.buffer == VK_NULL_HANDLE ||
                chunk.vertex_range.offset % sizeof(Vertex) != 0 ||
                chunk.index_range.offset % sizeof(uint32_t) != 0) {
                if (fd::state.active) ++indexed_rejections[1];
                return false;
            }
            const auto* lod =
                batch.lod < chunk.lods.size()
                ? &chunk.lods[batch.lod] : nullptr;
            const bool exact_lod0 = batch.lod == 0;
            const uint64_t page_first_index =
                chunk.index_range.offset / sizeof(uint32_t) +
                (exact_lod0
                    ? chunk.first_index
                    : (lod ? lod->first_index : chunk.first_index));
            const uint64_t page_vertex_offset =
                chunk.vertex_range.offset / sizeof(Vertex);
            if (page_first_index >
                    std::numeric_limits<uint32_t>::max() ||
                page_vertex_offset >
                    static_cast<uint64_t>(
                        std::numeric_limits<int32_t>::max())) {
                if (fd::state.active) ++indexed_rejections[2];
                return false;
            }
            if (!reserve_draw_items(
                    batch,
                    instance_count,
                    ChunkSubmissionPath::ChunkIndexedIndirect)) {
                if (fd::state.active) ++indexed_rejections[3];
                // A previous path already owns these Draw Items. Treat the
                // duplicate as handled so the caller cannot submit a direct
                // fallback for the same Chunk.
                return true;
            }
            prepared_commands.append(batch.indexed_group, {
                exact_lod0
                    ? chunk.index_count
                    : (lod ? lod->index_count : chunk.index_count),
                instance_count,
                static_cast<uint32_t>(page_first_index),
                static_cast<int32_t>(page_vertex_offset),
                first_instance,
            });
            ++reserved_fallback_commands;
            return true;
        };

    // Collection must not mutate command-buffer graphics state. All actual
    // chunk draws explicitly prepare their state after submission ownership
    // has been accepted. Binding 1 is the valid instance buffer bound above
    // (and restored after the compute/graphics pass transition).
    auto bind_chunk_batch = [&](ModelDrawBindingPhase phase,
                                const ChunkInstanceBatch& batch) {
        return emit_model_draw_bindings(phase, [&] {
            fd::Scope bind_profile(fd::Stage::PipelineBufferBind);
            if (bound_pipeline != batch.pipeline) {
                fd::count(fd::Counter::ModelPipelineBind);
                vkCmdBindPipeline(command_buffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS, batch.pipeline);
                bound_pipeline = batch.pipeline;
                ++frame_statistics_.pipeline_switches;
            }
            if (bound_texture_descriptor != batch.texture_descriptor) {
                fd::count(fd::Counter::ModelDescriptorBind);
                vkCmdBindDescriptorSets(command_buffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS, input.pipeline_layout,
                    1, 1, &batch.texture_descriptor, 0, nullptr);
                bound_texture_descriptor = batch.texture_descriptor;
                ++frame_statistics_.material_switches;
            }
            batch.mesh->bind_chunk(command_buffer, batch.chunk);
        });
    };
    auto push_instanced_mode = [&] {
        PushConstantObject push_constant{};
        push_constant.material_factors.w = 8.0f;
        vkCmdPushConstants(command_buffer, input.pipeline_layout,
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0, sizeof(PushConstantObject), &push_constant);
    };

    for (ChunkInstanceBatch& batch : instance_batches) {
        fd::count(fd::Counter::SubmitBatchVisit);
        if (batch.instances.empty()) continue;
        const uint32_t available =
            kMaximumGpuInstances - instance_write_cursor_;
        const uint32_t instance_count = instance_resources_valid
            ? std::min<uint32_t>(
                available,
                static_cast<uint32_t>(batch.instances.size()))
            : 0;
        if (instance_count > 0) {
            if (!batch.gpu_instances_written) {
                fd::Scope instance_upload_profile(fd::Stage::InstanceUpdate);
                const size_t bytes = instance_updates_.write<GpuInstanceData>(
                    image_index, instance_write_cursor_,
                    std::span<const GpuInstanceData>(batch.instances.data(), instance_count),
                    std::span<const uint64_t>(batch.instance_revisions.data(), instance_count),
                    static_cast<GpuInstanceData*>(instance_mapped));
                fd::count(fd::Counter::InstanceUploadBytes, bytes);
                fd::count(fd::Counter::InstanceCpuCopyBytes, bytes);
            } else {
                assert(
                    batch.gpu_instance_first ==
                    instance_write_cursor_);
            }
            const auto& gpu_chunk =
                batch.mesh->chunks()[batch.chunk];
            const auto* gpu_lod =
                batch.lod < gpu_chunk.lods.size()
                ? &gpu_chunk.lods[batch.lod] : nullptr;
            if (!batch.force_indexed_fallback && gpu_lod &&
                !gpu_lod->meshlets.empty()) {
                std::string meshlet_range_error;
                if (!input.visibility_system->validate_meshlet_ranges(
                        *batch.mesh,
                        batch.chunk,
                        batch.lod,
                        &meshlet_range_error))
                    batch.force_indexed_fallback = true;
            }
            const uint64_t meshlet_candidates =
                gpu_lod
                ? static_cast<uint64_t>(
                    gpu_lod->meshlets.size())
                : 0;
            input.visibility_system->record_meshlet_candidates(
                meshlet_candidates);
            if (!batch.force_indexed_fallback &&
                batch.occlusion_command_count > 0) {
                if (!reserve_draw_items(
                        batch,
                        instance_count,
                        ChunkSubmissionPath::MeshletIndirect)) {
                    instance_write_cursor_ += instance_count;
                    continue;
                }
                bind_chunk_batch(ModelDrawBindingPhase::MeshletDraw, batch);
                push_instanced_mode();
                input.visibility_system->record_meshlet_submitted(
                    batch.occlusion_command_count);
                const uint32_t vulkan_draw_calls =
                    submit_indirect_batch(
                    command_buffer,
                    indirect_buffer,
                    sizeof(VkDrawIndexedIndirectCommand) *
                        batch.occlusion_first_command,
                    batch.occlusion_command_count,
                    occlusion_count_buffers_[image_index],
                    (scene_view
                        ? 0
                        : sizeof(uint32_t) *
                            kMaximumMeshletDrawCommands) +
                        sizeof(uint32_t) *
                            batch.occlusion_first_command);
                result.draw_calls += vulkan_draw_calls;
                result.visible_meshlets +=
                    batch.occlusion_command_count;
                result.indirect_commands +=
                    batch.occlusion_command_count;
                ++result.indirect_batches;
                frame_statistics_.visible_meshlets +=
                    batch.occlusion_command_count;
                frame_statistics_.indirect_commands +=
                    batch.occlusion_command_count;
                ++frame_statistics_.indirect_batches;
                record_draw(
                    scene_view,
                    batch.mesh->source_handle().uuid,
                    false, false, true, false,
                    vulkan_draw_calls);
            } else {
                input.visibility_system->record_meshlet_fallback();
                input.visibility_system->record_meshlet_submitted(1);
                if (!queue_indexed_fallback(
                        batch,
                        instance_count,
                        instance_write_cursor_)) {
                    if (!reserve_draw_items(
                            batch,
                            instance_count,
                            ChunkSubmissionPath::DirectFallback)) {
                        instance_write_cursor_ += instance_count;
                        continue;
                    }
                    bind_chunk_batch(ModelDrawBindingPhase::DirectDraw, batch);
                    push_instanced_mode();
                    ++result.indexed_fallback_draws;
                    batch.mesh->draw_chunk_instanced(
                        command_buffer,
                        batch.chunk,
                        batch.lod,
                        instance_count,
                        instance_write_cursor_);
                    ++result.draw_calls;
                    record_draw(
                        scene_view,
                        batch.mesh->source_handle().uuid,
                        false, true, false, true);
                } else {
                    bind_chunk_batch(ModelDrawBindingPhase::IndexedCollection, batch);
                    fd::count(fd::Counter::DeferredCollectionBatches);
                    // Conservative count: the two unconditional chunk buffer
                    // binds removed from collection; pipeline/descriptor
                    // savings are reported by the actual native call counts.
                    fd::count(fd::Counter::SkippedBindingCalls, 2);
                }
            }
            instance_write_cursor_ += instance_count;
        }
        if (!instance_resources_valid && !batch.instances.empty())
            result.indexed_fallback_draws +=
                static_cast<uint32_t>(batch.instances.size());
        for (size_t index = instance_count;
             index < batch.instances.size();
             ++index) {
            if (index < batch.draw_item_keys.size() &&
                !reserve_draw_item(
                    batch.draw_item_keys[index],
                    batch,
                    ChunkSubmissionPath::DirectFallback))
                continue;
            bind_chunk_batch(ModelDrawBindingPhase::DirectDraw, batch);
            const GpuInstanceData& source = batch.instances[index];
            PushConstantObject push_constant{};
            push_constant.model = source.model;
            push_constant.normal_matrix = source.normal_matrix;
            push_constant.base_color = source.base_color;
            push_constant.material_factors = source.material_factors;
            vkCmdPushConstants(
                command_buffer,
                input.pipeline_layout,
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                0,
                sizeof(PushConstantObject),
                &push_constant);
            batch.mesh->draw_chunk(
                command_buffer, batch.chunk, batch.lod);
            ++result.draw_calls;
            record_draw(
                scene_view,
                batch.mesh->source_handle().uuid,
                false, true, false, true);
        }
    }

    traversal_profile.finish();
    fd::Scope indexed_profile(fd::Stage::IndexedCommandRecord);
    // Flatten every compatible small-Mesh batch into one contiguous region
    // of the per-frame Indirect Command Buffer. Each batch keeps a Range in
    // that region and is submitted with one MultiDrawIndirect call when the
    // device feature is enabled.
    prepared_commands.finish();
    fd::count(prepared_commands.rebuilt() ? fd::Counter::IndirectLayoutBuild
                                         : fd::Counter::IndirectLayoutReuse);
    fd::count(fd::Counter::IndirectCommandChanged, prepared_commands.changed());
    const auto& contiguous_indexed_commands = prepared_commands.commands();
    if (fd::state.active) {
        fd::Scope diagnostic_profile(fd::Stage::DiagnosticsOutput);
        if (!draw_batch_cache.geometry_splits_valid) {
            BatchSplitSnapshot snapshot;
            std::optional<BatchDiagnosticKey> previous;
            for (const auto& batch : instance_batches) {
                BatchDiagnosticKey key;
                key.pipeline = reinterpret_cast<uintptr_t>(batch.pipeline);
                key.descriptor = reinterpret_cast<uintptr_t>(batch.texture_descriptor);
                key.vertex_buffer = reinterpret_cast<uintptr_t>(batch.vertex_buffer);
                key.index_buffer = reinterpret_cast<uintptr_t>(batch.index_buffer);
                key.mesh = reinterpret_cast<uintptr_t>(batch.mesh.get());
                key.vertex_page = batch.vertex_page.value; key.index_page = batch.index_page.value;
                key.raster_variant = static_cast<uint32_t>(batch.instance_template.material_factors.w) & 7u;
                key.alpha_mode = static_cast<uint32_t>(batch.alpha_mode);
                key.chunk = batch.chunk; key.lod = batch.lod; key.material = batch.material_uuid;
                if (batch.diagnostic_textures) key.texture_sources = *batch.diagnostic_textures;
                if (previous) snapshot.boundary(*previous, key, true);
                previous = key;
                ++snapshot.batches;
                snapshot.source_items += batch.instances.size();
                snapshot.instanced_batches += batch.instances.size() > 1;
                snapshot.maximum_instances = std::max<uint64_t>(snapshot.maximum_instances, batch.instances.size());
            }
            draw_batch_cache.geometry_splits = snapshot;
            draw_batch_cache.geometry_splits_valid = true;
        }
        if (!draw_batch_cache.indexed_splits_valid || prepared_commands.rebuilt()) {
            BatchSplitSnapshot snapshot;
            std::optional<BatchDiagnosticKey> previous;
            for (size_t group : prepared_commands.order()) {
                const auto& batch = indexed_fallback_batches[group];
                BatchDiagnosticKey key;
                key.pipeline = reinterpret_cast<uintptr_t>(batch.pipeline);
                key.descriptor = reinterpret_cast<uintptr_t>(batch.texture_descriptor);
                key.vertex_buffer = reinterpret_cast<uintptr_t>(batch.vertex_buffer);
                key.index_buffer = reinterpret_cast<uintptr_t>(batch.index_buffer);
                key.vertex_page = batch.vertex_page.value; key.index_page = batch.index_page.value;
                key.raster_variant = batch.diagnostic_raster_variant;
                key.alpha_mode = static_cast<uint32_t>(batch.alpha_mode);
                key.lod = batch.lod; key.material = batch.material_uuid;
                if (previous) snapshot.boundary(*previous, key, false);
                previous = key;
                ++snapshot.batches;
            }
            snapshot.source_items = contiguous_indexed_commands.size();
            draw_batch_cache.indexed_splits = snapshot;
            draw_batch_cache.indexed_splits_valid = true;
        }
        if (!draw_batch_cache.last_split_trace_frame ||
            frame_serial_ - draw_batch_cache.last_split_trace_frame >= 300) {
            const char* view = scene_view ? "Scene" : "Game";
            const auto report = [&](const char* stage, const BatchSplitSnapshot& snapshot, bool instancing) {
                SENTWIN_TRACE("BATCH_SPLIT_SUMMARY View={} Stage={} Frame={} Batches={} SourceItems={} "
                    "AdjacentBoundaries={} InstancedBatches={} MaxInstances={} UnknownTexturePairs={} "
                    "NonExclusive=true ShaderKeywordAxis=NotPresent RasterVariant=AlphaAndCull",
                    view, stage, frame_serial_, snapshot.batches, snapshot.source_items, snapshot.boundaries,
                    snapshot.instanced_batches, snapshot.maximum_instances, snapshot.unknown_texture_pairs);
                for (size_t i = 0; i < batch_difference_count; ++i) {
                    if (!instancing && (i == static_cast<size_t>(BatchDifference::Mesh) ||
                        i == static_cast<size_t>(BatchDifference::Chunk) ||
                        i == static_cast<size_t>(BatchDifference::TextureSources))) continue;
                    SENTWIN_TRACE("BATCH_SPLIT_FIELD View={} Stage={} Field={} AdjacentDifferences={} "
                        "ObservationOnly=true", view, stage, batch_difference_names[i], snapshot.differences[i]);
                }
            };
            report("Instancing", draw_batch_cache.geometry_splits, true);
            report("IndexedMDI", draw_batch_cache.indexed_splits, false);
            SENTWIN_TRACE("BATCH_SPLIT_FALLBACK View={} Frame={} ThisFrameUnavailableOrCapacity={} "
                "InvalidRangeOrAlignment={} OffsetOverflow={} DuplicateRejected={} MDIEnabled={}",
                view, frame_serial_, indexed_rejections[0], indexed_rejections[1], indexed_rejections[2],
                indexed_rejections[3], multi_draw_indirect_enabled_);
            draw_batch_cache.last_split_trace_frame = frame_serial_;
        }
    }
    const uint32_t indexed_command_first = indirect_write_cursor_;
    if (!contiguous_indexed_commands.empty()) {
        assert(
            indirect_write_cursor_ +
                contiguous_indexed_commands.size() <=
            kMaximumMeshletDrawCommands);
        const size_t copied = indirect_updates_.write(image_index, indirect_write_cursor_,
            contiguous_indexed_commands,
            static_cast<VkDrawIndexedIndirectCommand*>(indirect_mapped));
        fd::count(fd::Counter::IndirectUploadBytes, copied);
        // HOST_COHERENT mapped writes complete before vkQueueSubmit, whose
        // host-to-device domain operation makes them available. Do not insert
        // a HOST-stage barrier inside this active graphics render pass.
        // Compute-produced commands keep the existing compute->indirect barrier.
        indirect_write_cursor_ += static_cast<uint32_t>(
            contiguous_indexed_commands.size());
    }

    // Fresh page-binding state: preceding meshlet/direct draws can have
    // chunk-relative offsets. Never inherit it across command buffers,
    // render passes, layouts or compute/graphics transitions.
    ModelDrawBindingState indexed_page_bindings;
    for (size_t group_index : prepared_commands.order()) {
        const IndexedFallbackBatch& batch = indexed_fallback_batches[group_index];
        const auto command_range = prepared_commands.range(group_index);
        fd::count(fd::Counter::IndexedBatchVisit);
        if (command_range.count == 0) continue;
        emit_model_draw_bindings(ModelDrawBindingPhase::IndexedSubmission, [&] {
            fd::Scope indexed_bind_profile(fd::Stage::PipelineBufferBind);
            if (bound_pipeline != batch.pipeline) {
                fd::count(fd::Counter::ModelPipelineBind);
                vkCmdBindPipeline(
                    command_buffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    batch.pipeline);
                bound_pipeline = batch.pipeline;
                ++frame_statistics_.pipeline_switches;
            }
            if (bound_texture_descriptor != batch.texture_descriptor) {
                fd::count(fd::Counter::ModelDescriptorBind);
                vkCmdBindDescriptorSets(
                    command_buffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    input.pipeline_layout, 1, 1,
                    &batch.texture_descriptor, 0, nullptr);
                bound_texture_descriptor = batch.texture_descriptor;
                ++frame_statistics_.material_switches;
            }
            const VkDeviceSize page_offset = 0;
            if (indexed_page_bindings.require_vertex(
                    reinterpret_cast<uintptr_t>(batch.vertex_buffer), page_offset)) {
                fd::count(fd::Counter::ModelVertexBind);
                vkCmdBindVertexBuffers(command_buffer, 0, 1,
                    &batch.vertex_buffer, &page_offset);
            } else {
                fd::count(fd::Counter::SkippedBindingCalls);
            }
            if (indexed_page_bindings.require_index(
                    reinterpret_cast<uintptr_t>(batch.index_buffer), 0,
                    VK_INDEX_TYPE_UINT32)) {
                fd::count(fd::Counter::ModelIndexBind);
                vkCmdBindIndexBuffer(command_buffer, batch.index_buffer,
                    0, VK_INDEX_TYPE_UINT32);
            } else {
                fd::count(fd::Counter::SkippedBindingCalls);
            }
        });
        // Direct overflow draws carry object push constants. Indexed draws
        // must restore instance addressing instead of relying on collection
        // having left the correct mode in the command buffer.
        push_instanced_mode();
        const uint32_t vulkan_draw_calls =
            submit_indirect_batch(
            command_buffer,
            indirect_buffer,
            (indexed_command_first + command_range.first) *
                sizeof(VkDrawIndexedIndirectCommand),
            command_range.count);
        result.draw_calls += vulkan_draw_calls;
        result.indexed_fallback_draws += vulkan_draw_calls;
        result.indexed_indirect_commands +=
            command_range.count;
        ++result.indexed_indirect_batches;
        frame_statistics_.indexed_indirect_commands +=
            command_range.count;
        ++frame_statistics_.indexed_indirect_batches;
        if (fd::state.active)
            for (size_t i = command_range.first; i < command_range.first + command_range.count; ++i)
                frame_statistics_.submitted_indexed_instances += contiguous_indexed_commands[i].instanceCount;
        record_draw(
            scene_view,
            batch.mesh_uuid,
            false, true, false, true,
            vulkan_draw_calls);
    }

    indexed_profile.finish();
    fd::Scope legacy_profile(fd::Stage::LegacyCommandRecord);
    std::size_t skin_draw = 0;
    // Imported models retain their ModelNode hierarchy. Non-chunk legacy
    // meshes keep the direct draw path; Chunk meshes were submitted above.
    // instance nodes without flattening them into independent scene mesh entries.
    for (const auto& draw : visible_draws.legacy_models) {
        const ModelInstance* instance = draw.instance;
        const std::shared_ptr<GpuMesh>& gpu_mesh = draw.gpu_mesh;
        const bool skinned = gpu_mesh->skinned();
        std::size_t palette_base = 0;
        if (skinned) {
            if (!draw.skin_palette || draw.skin_palette->empty() ||
                draw.skin_palette->size() > sentwin::assets::kSkinBoneLimit ||
                input.image_index >= skin_palette_sets_.size()) continue;
            if (skin_draw >= 64) {
                if (!skin_budget_reported_) SENTWIN_WARN("Skin palette budget exceeded; excess skinned draws are hidden");
                skin_budget_reported_ = true;
                continue;
            }
            palette_base = ((input.scene_view ? 0 : 64) + skin_draw++) * sentwin::assets::kSkinBoneLimit;
            auto* data = static_cast<std::byte*>(instance_buffers_mapped_[input.image_index]) +
                sizeof(GpuInstanceData) * kMaximumGpuInstances + palette_base * sizeof(glm::mat4);
            std::memcpy(data, draw.skin_palette->data(), draw.skin_palette->size() * sizeof(glm::mat4));
            const auto descriptor = skin_palette_sets_[input.image_index];
            vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, input.pipeline_layout,
                2, 1, &descriptor, 0, nullptr);
        }
        gpu_mesh->bind(command_buffer);
        const auto& submeshes = gpu_mesh->submeshes();
        ++frame_statistics_.draw_batches;
        ++frame_statistics_.instances;
        for (size_t submesh_index = 0;
             submesh_index < submeshes.size();
             ++submesh_index) {
            fd::count(fd::Counter::LegacySubmeshVisit);
            fd::count(fd::Counter::MaterialLookup);
            const auto* override = find_model_render_material_override(draw.embedded_materials,
                gpu_mesh->source_handle().uuid, static_cast<uint32_t>(submesh_index));
            const ModelInstanceMaterial& material =
                override ? *override->surface :
                    instance->material(draw.node_index,gpu_mesh->source_handle().uuid,
                        static_cast<uint32_t>(submesh_index),submeshes[submesh_index].material_ref);
            const bool alpha_blend =
                material.alpha_mode ==
                sentwin::assets::AlphaMode::Blend;
            const bool effective_double_sided = skinned || material.double_sided;
            const bool mirrored = transform_reverses_winding(draw.transform);
            VkPipeline material_pipeline = input.graphics_pipeline;
            if (alpha_blend) {
                material_pipeline = effective_double_sided
                    ? input.blend_double_sided_pipeline
                    : input.blend_pipeline;
            } else if (effective_double_sided) {
                material_pipeline = input.double_sided_pipeline;
            }
            if (!effective_double_sided && mirrored) {
                material_pipeline = alpha_blend ? input.blend_mirrored_pipeline : input.mirrored_pipeline;
            }
            if (skinned) material_pipeline = alpha_blend ? input.skinned_blend_pipeline : input.skinned_pipeline;
            if (!material_pipeline) continue;
            if (bound_pipeline != material_pipeline) {
                fd::count(fd::Counter::ModelPipelineBind);
                vkCmdBindPipeline(
                    command_buffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    material_pipeline);
                bound_pipeline = material_pipeline;
                ++frame_statistics_.pipeline_switches;
            }
            VulkanTextureHandle texture_handle =
                input.texture_system->request_material(
                    model_texture_demand(material));
            if (!texture_handle.valid())
                texture_handle =
                    input.texture_system->fallback_handle();
            const VkDescriptorSet material_descriptor =
                texture_handle.bindable_descriptor();
            if (bound_texture_descriptor !=
                material_descriptor) {
                fd::count(fd::Counter::ModelDescriptorBind);
                vkCmdBindDescriptorSets(
                    command_buffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    input.pipeline_layout, 1, 1,
                    &material_descriptor, 0, nullptr);
                bound_texture_descriptor =
                    material_descriptor;
                ++frame_statistics_.material_switches;
            }

            PushConstantObject push_constant{};
            push_constant.model = draw.transform;
            push_constant.normal_matrix =
                glm::transpose(glm::inverse(push_constant.model));
            if (skinned) push_constant.normal_matrix[3][3] = static_cast<float>(palette_base);
            push_constant.base_color = material.base_color;
            push_constant.material_factors = glm::vec4(
                material.metallic,
                material.roughness,
                material.alpha_cutoff,
                model_material_flags(material, effective_double_sided));
            vkCmdPushConstants(
                command_buffer,
                input.pipeline_layout,
                VK_SHADER_STAGE_VERTEX_BIT |
                    VK_SHADER_STAGE_FRAGMENT_BIT,
                0,
                sizeof(PushConstantObject),
                &push_constant);
            gpu_mesh->draw_submesh(
                command_buffer, submesh_index);
            if (skinned) ++result.skinned_draw_calls;
            ++result.draw_calls;
            record_draw(
                scene_view,
                gpu_mesh->source_handle().uuid,
                true, false, false, false);
        }
    }


    legacy_profile.finish();
    if (prepare_cull) {
        if(cull_timestamp_query_pool_)vkCmdWriteTimestamp(
            command_buffer,
            VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT,
            cull_timestamp_query_pool_,
            cull_query_first + 4);
    }
    gpu_marker(fd::GpuPass::SceneGeometry, fd::GpuPass::GameGeometry, true,result.draw_calls!=0);
    result.gpu_work_recorded|=result.draw_calls!=0;
    return result;
}

} // namespace sentwin::rhi::vulkan
