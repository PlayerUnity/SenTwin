#include "VulkanHiZPyramid.h"
#include "GpuTimestampRecorder.h"

#include "../../VulkanBufferUtils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <stdexcept>

namespace sentwin::rhi::vulkan {
namespace {

std::vector<char> read_binary(const std::string& path) {
    std::ifstream file(path, std::ios::ate | std::ios::binary);
    if (!file) throw std::runtime_error("Cannot open Hi-Z shader: " + path);
    const size_t size = static_cast<size_t>(file.tellg());
    std::vector<char> bytes(size);
    file.seekg(0);
    file.read(bytes.data(), static_cast<std::streamsize>(size));
    return bytes;
}

} // namespace

void VulkanHiZPyramid::init(
    VulkanContext* context,
    VkExtent2D extent,
    VkImageView depth_view,
    const std::filesystem::path& shader_root,uint32_t queue_family) {
    context_ = context;
    queue_family_=queue_family;
    if (shader_root.empty() || !shader_root.is_absolute())
        throw std::invalid_argument(
            "Hi-Z ShaderRoot must come from EditorRuntimeContext");
    shader_root_ = shader_root.lexically_normal();
    extent_ = {std::max(1u, extent.width), std::max(1u, extent.height)};
    create_resources(depth_view);
}

void VulkanHiZPyramid::recreate(
    VkExtent2D extent,
    VkImageView depth_view) {
    cleanup_resources(true);
    extent_ = {std::max(1u, extent.width), std::max(1u, extent.height)};
    create_resources(depth_view);
}

void VulkanHiZPyramid::create_resources(VkImageView depth_view) {
    mip_count_ = 1 + static_cast<uint32_t>(std::floor(std::log2(
        static_cast<double>(std::max(extent_.width, extent_.height)))));
    create_vulkan_image(
        context_->physical_device(), context_->device(),
        extent_.width, extent_.height, VK_FORMAT_R32_SFLOAT,
        VK_IMAGE_TILING_OPTIMAL,
        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        image_, memory_, mip_count_);
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(
        context_->physical_device(), &properties);
    timestamp_period_nanoseconds_ =
        properties.limits.timestampPeriod;
    constexpr uint32_t kTrackedImages = 8;
    VkQueryPoolCreateInfo query_info{};
    query_info.sType =
        VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    query_info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    query_info.queryCount = kTrackedImages * 2;
    const auto support=timestamp_support(context_->physical_device(),queue_family_);
    timestamp_bits_=support.bits;last_build_time_valid_=false;
    if(support.state==gd::GpuSampleState::Valid && properties.limits.timestampComputeAndGraphics)
        if(vkCreateQueryPool(context_->device(),&query_info,nullptr,&timestamp_query_pool_)!=VK_SUCCESS)timestamp_query_pool_=VK_NULL_HANDLE;
    timestamp_pending_.assign(kTrackedImages, false);
    image_view_ = create_vulkan_image_view(
        context_->device(), image_, VK_FORMAT_R32_SFLOAT,
        VK_IMAGE_ASPECT_COLOR_BIT, mip_count_);
    mip_views_.resize(mip_count_);
    for (uint32_t mip = 0; mip < mip_count_; ++mip) {
        VkImageViewCreateInfo view{};
        view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view.image = image_;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = VK_FORMAT_R32_SFLOAT;
        view.subresourceRange = {
            VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, 0, 1};
        check_vk(vkCreateImageView(
            context_->device(), &view, nullptr, &mip_views_[mip]),
            "Failed to create Hi-Z mip view");
    }
    VkSamplerCreateInfo sampler_info{};
    sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler_info.magFilter = VK_FILTER_NEAREST;
    sampler_info.minFilter = VK_FILTER_NEAREST;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.maxLod = static_cast<float>(mip_count_ - 1);
    check_vk(vkCreateSampler(
        context_->device(), &sampler_info, nullptr, &sampler_),
        "Failed to create Hi-Z sampler");

    std::array<VkDescriptorSetLayoutBinding, 2> bindings{};
    bindings[0] = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
        VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[1] = {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1,
        VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo layout{};
    layout.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout.bindingCount = static_cast<uint32_t>(bindings.size());
    layout.pBindings = bindings.data();
    if (descriptor_layout_ == VK_NULL_HANDLE)
        check_vk(vkCreateDescriptorSetLayout(
            context_->device(), &layout, nullptr, &descriptor_layout_),
            "Failed to create Hi-Z descriptor layout");
    std::array<VkDescriptorPoolSize, 2> pool_sizes{{
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, mip_count_},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, mip_count_},
    }};
    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.maxSets = mip_count_;
    pool.poolSizeCount = static_cast<uint32_t>(pool_sizes.size());
    pool.pPoolSizes = pool_sizes.data();
    check_vk(vkCreateDescriptorPool(
        context_->device(), &pool, nullptr, &descriptor_pool_),
        "Failed to create Hi-Z descriptor pool");
    std::vector<VkDescriptorSetLayout> layouts(
        mip_count_, descriptor_layout_);
    descriptor_sets_.resize(mip_count_);
    VkDescriptorSetAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate.descriptorPool = descriptor_pool_;
    allocate.descriptorSetCount = mip_count_;
    allocate.pSetLayouts = layouts.data();
    check_vk(vkAllocateDescriptorSets(
        context_->device(), &allocate, descriptor_sets_.data()),
        "Failed to allocate Hi-Z descriptor sets");
    for (uint32_t mip = 0; mip < mip_count_; ++mip) {
        VkDescriptorImageInfo source{
            sampler_, mip == 0 ? depth_view : image_view_,
            mip == 0 ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                     : VK_IMAGE_LAYOUT_GENERAL};
        VkDescriptorImageInfo target{
            VK_NULL_HANDLE, mip_views_[mip], VK_IMAGE_LAYOUT_GENERAL};
        std::array<VkWriteDescriptorSet, 2> writes{};
        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = descriptor_sets_[mip];
        writes[0].dstBinding = 0;
        writes[0].descriptorCount = 1;
        writes[0].descriptorType =
            VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[0].pImageInfo = &source;
        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = descriptor_sets_[mip];
        writes[1].dstBinding = 1;
        writes[1].descriptorCount = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[1].pImageInfo = &target;
        vkUpdateDescriptorSets(
            context_->device(), static_cast<uint32_t>(writes.size()),
            writes.data(), 0, nullptr);
    }
    image_initialized_ = false;
    depth_history_valid_ = false;
    // Resolution and mip count do not change the compute pipeline ABI.
    if (pipeline_ != VK_NULL_HANDLE) return;
    VkPushConstantRange push{
        VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(int32_t) * 4};
    VkPipelineLayoutCreateInfo pipeline_layout{};
    pipeline_layout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipeline_layout.setLayoutCount = 1;
    pipeline_layout.pSetLayouts = &descriptor_layout_;
    pipeline_layout.pushConstantRangeCount = 1;
    pipeline_layout.pPushConstantRanges = &push;
    check_vk(vkCreatePipelineLayout(
        context_->device(), &pipeline_layout, nullptr, &pipeline_layout_),
        "Failed to create Hi-Z pipeline layout");
    const auto bytes = read_binary(
        (shader_root_ / "hiz_build.comp.spv").string());
    const VkShaderModule module = create_shader_module(bytes);
    VkComputePipelineCreateInfo pipeline{};
    pipeline.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipeline.stage.sType =
        VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pipeline.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    pipeline.stage.module = module;
    pipeline.stage.pName = "main";
    pipeline.layout = pipeline_layout_;
    const auto result = vkCreateComputePipelines(
        context_->device(), VK_NULL_HANDLE, 1, &pipeline,
        nullptr, &pipeline_);
    vkDestroyShaderModule(context_->device(), module, nullptr);
    check_vk(result, "Failed to create Hi-Z compute pipeline");
    image_initialized_ = false;
    depth_history_valid_ = false;
}

VkShaderModule VulkanHiZPyramid::create_shader_module(
    const std::vector<char>& bytes) {
    VkShaderModuleCreateInfo create{};
    create.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    create.codeSize = bytes.size();
    create.pCode = reinterpret_cast<const uint32_t*>(bytes.data());
    VkShaderModule module = VK_NULL_HANDLE;
    check_vk(vkCreateShaderModule(
        context_->device(), &create, nullptr, &module),
        "Failed to create Hi-Z shader module");
    return module;
}

void VulkanHiZPyramid::record_prepare(VkCommandBuffer command_buffer) {
    if (image_initialized_ || image_ == VK_NULL_HANDLE) return;
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image_;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mip_count_, 0, 1};
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(command_buffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &barrier);
    image_initialized_ = true;
}

bool VulkanHiZPyramid::record_build(
    VkCommandBuffer command_buffer,
    uint32_t image_index) {
    if (!depth_history_valid_) return false;
    if (image_index >= timestamp_pending_.size()) return false;
    record_prepare(command_buffer);
    const uint32_t query_first = image_index * 2;
    if (timestamp_query_pool_ && timestamp_pending_[image_index]) {
        std::array<uint64_t, 4> timestamps{};
        last_build_time_valid_=false;
        if (vkGetQueryPoolResults(
                context_->device(), timestamp_query_pool_,
                query_first, 2, sizeof(timestamps),
                timestamps.data(), sizeof(uint64_t)*2,
                VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WITH_AVAILABILITY_BIT) == VK_SUCCESS && timestamps[1] && timestamps[3]) {
            last_build_milliseconds_=gd::timestamp_milliseconds(timestamps[0],timestamps[2],timestamp_bits_,timestamp_period_nanoseconds_);
            last_build_time_valid_=last_build_milliseconds_>=0;
        }
        timestamp_pending_[image_index] = false;
    }
    if(timestamp_query_pool_)vkCmdResetQueryPool(
        command_buffer, timestamp_query_pool_,
        query_first, 2);
    if(timestamp_query_pool_)vkCmdWriteTimestamp(
        command_buffer,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        timestamp_query_pool_, query_first);
    VkImageMemoryBarrier image_barrier{};
    image_barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    image_barrier.oldLayout = image_initialized_
        ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED;
    image_barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    image_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    image_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    image_barrier.image = image_;
    image_barrier.subresourceRange = {
        VK_IMAGE_ASPECT_COLOR_BIT, 0, mip_count_, 0, 1};
    image_barrier.srcAccessMask = image_initialized_
        ? VK_ACCESS_SHADER_READ_BIT : 0;
    image_barrier.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(
        command_buffer,
        image_initialized_ ? VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT
                           : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &image_barrier);
    vkCmdBindPipeline(
        command_buffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
    uint32_t width = extent_.width;
    uint32_t height = extent_.height;
    for (uint32_t mip = 0; mip < mip_count_; ++mip) {
        vkCmdBindDescriptorSets(
            command_buffer, VK_PIPELINE_BIND_POINT_COMPUTE,
            pipeline_layout_, 0, 1, &descriptor_sets_[mip],
            0, nullptr);
        const int32_t constants[4]{
            mip == 0 ? -1 : static_cast<int32_t>(mip - 1),
            static_cast<int32_t>(width),
            static_cast<int32_t>(height),
            0};
        vkCmdPushConstants(
            command_buffer, pipeline_layout_, VK_SHADER_STAGE_COMPUTE_BIT,
            0, sizeof(constants), constants);
        vkCmdDispatch(
            command_buffer, (width + 7) / 8, (height + 7) / 8, 1);
        VkMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        barrier.dstAccessMask =
            VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        vkCmdPipelineBarrier(
            command_buffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
            1, &barrier, 0, nullptr, 0, nullptr);
        width = std::max(1u, (width + 1) / 2);
        height = std::max(1u, (height + 1) / 2);
    }
    image_initialized_ = true;
    if(timestamp_query_pool_)vkCmdWriteTimestamp(
        command_buffer,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        timestamp_query_pool_, query_first + 1);
    timestamp_pending_[image_index] = timestamp_query_pool_!=VK_NULL_HANDLE;
    return true;
}

void VulkanHiZPyramid::cleanup() {
    cleanup_resources(false);
}

void VulkanHiZPyramid::cleanup_resources(bool preserve_pipeline) {
    if (!context_) return;
    const VkDevice device = context_->device();
    if (!preserve_pipeline && pipeline_) vkDestroyPipeline(device, pipeline_, nullptr);
    if (timestamp_query_pool_)
        vkDestroyQueryPool(
            device, timestamp_query_pool_, nullptr);
    if (!preserve_pipeline && pipeline_layout_)
        vkDestroyPipelineLayout(device, pipeline_layout_, nullptr);
    if (descriptor_pool_)
        vkDestroyDescriptorPool(device, descriptor_pool_, nullptr);
    if (!preserve_pipeline && descriptor_layout_)
        vkDestroyDescriptorSetLayout(device, descriptor_layout_, nullptr);
    if (sampler_) vkDestroySampler(device, sampler_, nullptr);
    for (VkImageView view : mip_views_)
        if (view) vkDestroyImageView(device, view, nullptr);
    if (image_view_) vkDestroyImageView(device, image_view_, nullptr);
    if (image_) vkDestroyImage(device, image_, nullptr);
    if (memory_) vkFreeMemory(device, memory_, nullptr);
    if (!preserve_pipeline) pipeline_ = VK_NULL_HANDLE;
    timestamp_query_pool_ = VK_NULL_HANDLE;
    timestamp_pending_.clear();
    last_build_milliseconds_ = 0.0;
    if (!preserve_pipeline) pipeline_layout_ = VK_NULL_HANDLE;
    descriptor_pool_ = VK_NULL_HANDLE;
    if (!preserve_pipeline) descriptor_layout_ = VK_NULL_HANDLE;
    sampler_ = VK_NULL_HANDLE;
    mip_views_.clear();
    descriptor_sets_.clear();
    image_view_ = VK_NULL_HANDLE;
    image_ = VK_NULL_HANDLE;
    memory_ = VK_NULL_HANDLE;
    mip_count_ = 0;
    image_initialized_ = false;
    depth_history_valid_ = false;
}

} // namespace sentwin::rhi::vulkan
