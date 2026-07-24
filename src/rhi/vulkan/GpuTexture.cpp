#include "GpuTexture.h"

#include "../../VulkanBufferUtils.h"

#include <cstring>
#include <vector>

namespace nexus::rhi::vulkan {
namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) *error = message;
}

VkFormat vk_format(assets::PixelFormat format) {
    switch (format) {
    case assets::PixelFormat::Rgba8Unorm: return VK_FORMAT_R8G8B8A8_UNORM;
    case assets::PixelFormat::Rgba8Srgb: return VK_FORMAT_R8G8B8A8_SRGB;
    default: return VK_FORMAT_UNDEFINED;
    }
}

VkSamplerAddressMode vk_address(assets::TextureAddressMode mode) {
    switch (mode) {
    case assets::TextureAddressMode::MirroredRepeat:
        return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case assets::TextureAddressMode::ClampToEdge:
        return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    case assets::TextureAddressMode::ClampToBorder:
        return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    default: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    }
}

} // namespace

GpuTexture::~GpuTexture() { destroy(); }

bool GpuTexture::upload(
    VkPhysicalDevice physical_device,
    VkDevice device,
    VkCommandPool command_pool,
    VkQueue queue,
    const assets::TextureAsset& texture,
    std::string* error) {
    std::string validation_error;
    if (!texture.validate(&validation_error)) {
        set_error(error, "Cannot upload invalid TextureAsset: " + validation_error);
        return false;
    }
    const VkFormat format = vk_format(texture.format);
    if (format == VK_FORMAT_UNDEFINED ||
        texture.dimension != assets::TextureDimension::Texture2D ||
        texture.array_layers != 1) {
        set_error(error, "GpuTexture currently supports single-layer RGBA8 Texture2D assets");
        return false;
    }

    destroy();
    device_ = device;
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory staging_memory = VK_NULL_HANDLE;
    VkCommandBuffer command = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    try {
        create_vulkan_buffer(
            physical_device, device, texture.data.size(),
            VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            staging, staging_memory);
        void* mapped = nullptr;
        check_vk(vkMapMemory(
            device, staging_memory, 0, texture.data.size(), 0, &mapped),
            "Failed to map texture staging buffer");
        std::memcpy(mapped, texture.data.data(), texture.data.size());
        vkUnmapMemory(device, staging_memory);

        create_vulkan_image(
            physical_device, device, texture.width, texture.height, format,
            VK_IMAGE_TILING_OPTIMAL,
            VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
            image_, memory_, texture.mip_count);

        VkCommandBufferAllocateInfo allocate{};
        allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocate.commandPool = command_pool;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        check_vk(vkAllocateCommandBuffers(device, &allocate, &command),
            "Failed to allocate texture upload command buffer");
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check_vk(vkBeginCommandBuffer(command, &begin),
            "Failed to begin texture upload command buffer");

        VkImageMemoryBarrier to_transfer{};
        to_transfer.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        to_transfer.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        to_transfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        to_transfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        to_transfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        to_transfer.image = image_;
        to_transfer.subresourceRange = {
            VK_IMAGE_ASPECT_COLOR_BIT, 0, texture.mip_count, 0, 1};
        to_transfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
            1, &to_transfer);

        std::vector<VkBufferImageCopy> regions;
        regions.reserve(texture.mip_levels.size());
        for (const assets::TextureMipLevel& mip : texture.mip_levels) {
            VkBufferImageCopy region{};
            region.bufferOffset = mip.byte_offset;
            region.imageSubresource = {
                VK_IMAGE_ASPECT_COLOR_BIT, mip.mip_level, 0, 1};
            region.imageExtent = {mip.width, mip.height, 1};
            regions.push_back(region);
        }
        vkCmdCopyBufferToImage(command, staging, image_,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            static_cast<uint32_t>(regions.size()), regions.data());

        VkImageMemoryBarrier to_shader = to_transfer;
        to_shader.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        to_shader.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        to_shader.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        to_shader.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr,
            1, &to_shader);
        check_vk(vkEndCommandBuffer(command),
            "Failed to end texture upload command buffer");
        VkFenceCreateInfo fence_info{};
        fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        check_vk(vkCreateFence(device, &fence_info, nullptr, &fence),
            "Failed to create texture upload fence");
        VkSubmitInfo submit{};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &command;
        check_vk(vkQueueSubmit(queue, 1, &submit, fence),
            "Failed to submit texture upload");
        check_vk(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX),
            "Failed waiting for texture upload");

        image_view_ = create_vulkan_image_view(
            device, image_, format, VK_IMAGE_ASPECT_COLOR_BIT,
            texture.mip_count);
        VkSamplerCreateInfo sampler_info{};
        sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sampler_info.magFilter = texture.sampler.mag_filter ==
            assets::TextureFilter::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
        sampler_info.minFilter = texture.sampler.min_filter ==
            assets::TextureFilter::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
        sampler_info.mipmapMode = texture.sampler.mip_filter ==
            assets::TextureFilter::Nearest
            ? VK_SAMPLER_MIPMAP_MODE_NEAREST : VK_SAMPLER_MIPMAP_MODE_LINEAR;
        sampler_info.addressModeU = vk_address(texture.sampler.address_u);
        sampler_info.addressModeV = vk_address(texture.sampler.address_v);
        sampler_info.addressModeW = vk_address(texture.sampler.address_w);
        sampler_info.maxLod = static_cast<float>(texture.mip_count - 1);
        sampler_info.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        check_vk(vkCreateSampler(device, &sampler_info, nullptr, &sampler_),
            "Failed to create texture sampler");
        source_handle_ = texture.handle;
    } catch (const std::exception& exception) {
        set_error(error, exception.what());
        if (fence) vkDestroyFence(device, fence, nullptr);
        if (command) vkFreeCommandBuffers(device, command_pool, 1, &command);
        if (staging) vkDestroyBuffer(device, staging, nullptr);
        if (staging_memory) vkFreeMemory(device, staging_memory, nullptr);
        destroy();
        return false;
    }
    vkDestroyFence(device, fence, nullptr);
    vkFreeCommandBuffers(device, command_pool, 1, &command);
    vkDestroyBuffer(device, staging, nullptr);
    vkFreeMemory(device, staging_memory, nullptr);
    return true;
}

void GpuTexture::destroy() {
    if (device_ != VK_NULL_HANDLE) {
        if (sampler_) vkDestroySampler(device_, sampler_, nullptr);
        if (image_view_) vkDestroyImageView(device_, image_view_, nullptr);
        if (image_) vkDestroyImage(device_, image_, nullptr);
        if (memory_) vkFreeMemory(device_, memory_, nullptr);
    }
    sampler_ = VK_NULL_HANDLE;
    image_view_ = VK_NULL_HANDLE;
    image_ = VK_NULL_HANDLE;
    memory_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
    source_handle_ = {};
}

} // namespace nexus::rhi::vulkan
