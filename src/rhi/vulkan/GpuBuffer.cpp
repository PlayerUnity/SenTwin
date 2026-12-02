#include "GpuBuffer.h"

#include "../../VulkanBufferUtils.h"
#include "../../core/Log.h"

#include <cstring>
#include <exception>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) *error = message;
}

bool copy_buffer_immediate(
    VkDevice device,
    VkCommandPool command_pool,
    VkQueue queue,
    VkBuffer source,
    VkBuffer destination,
    VkDeviceSize size,
    std::string* error) {
    VkCommandBuffer command_buffer = VK_NULL_HANDLE;
    VkCommandBufferAllocateInfo allocate_info{};
    allocate_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocate_info.commandPool = command_pool;
    allocate_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate_info.commandBufferCount = 1;
    VkResult result = vkAllocateCommandBuffers(device, &allocate_info, &command_buffer);
    if (result != VK_SUCCESS) {
        set_error(error, "Cannot allocate Vulkan transfer command buffer: " +
            std::string(vk_result_to_string(result)));
        return false;
    }

    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    result = vkBeginCommandBuffer(command_buffer, &begin_info);
    if (result == VK_SUCCESS) {
        VkBufferCopy copy_region{};
        copy_region.size = size;
        vkCmdCopyBuffer(command_buffer, source, destination, 1, &copy_region);
        result = vkEndCommandBuffer(command_buffer);
    }
    VkFence fence = VK_NULL_HANDLE;
    if (result == VK_SUCCESS) {
        VkFenceCreateInfo fence_info{};
        fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        result = vkCreateFence(device, &fence_info, nullptr, &fence);
    }
    if (result == VK_SUCCESS) {
        VkSubmitInfo submit_info{};
        submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit_info.commandBufferCount = 1;
        submit_info.pCommandBuffers = &command_buffer;
        result = vkQueueSubmit(queue, 1, &submit_info, fence);
    }
    if (result == VK_SUCCESS) {
        result = vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX);
    }
    if (fence != VK_NULL_HANDLE) vkDestroyFence(device, fence, nullptr);
    vkFreeCommandBuffers(device, command_pool, 1, &command_buffer);
    if (result != VK_SUCCESS) {
        set_error(error, "Vulkan buffer transfer failed: " +
            std::string(vk_result_to_string(result)));
        return false;
    }
    return true;
}

} // namespace

namespace sentwin::rhi::vulkan {

GpuBuffer::~GpuBuffer() {
    destroy();
}

bool GpuBuffer::allocate_device_local(
    VkPhysicalDevice physical_device,
    VkDevice device,
    VkDeviceSize size,
    VkBufferUsageFlags final_usage,
    std::string* error) {
    if (physical_device == VK_NULL_HANDLE || device == VK_NULL_HANDLE || size == 0) {
        set_error(error, "GpuBuffer allocation arguments are invalid");
        return false;
    }
    destroy();
    try {
        device_ = device;
        create_vulkan_buffer(
            physical_device,
            device,
            size,
            VK_BUFFER_USAGE_TRANSFER_DST_BIT | final_usage,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
            buffer_,
            memory_);
        size_ = size;
        return true;
    } catch (const std::exception& exception) {
        destroy();
        set_error(error, exception.what());
        return false;
    }
}

bool GpuBuffer::upload_device_local(
    VkPhysicalDevice physical_device,
    VkDevice device,
    VkCommandPool command_pool,
    VkQueue transfer_queue,
    const void* data,
    VkDeviceSize size,
    VkBufferUsageFlags final_usage,
    const char* debug_name,
    std::string* error) {
    if (physical_device == VK_NULL_HANDLE || device == VK_NULL_HANDLE ||
        command_pool == VK_NULL_HANDLE || transfer_queue == VK_NULL_HANDLE ||
        data == nullptr || size == 0) {
        set_error(error, "GpuBuffer upload arguments are invalid");
        return false;
    }
    destroy();

    VkBuffer staging_buffer = VK_NULL_HANDLE;
    VkDeviceMemory staging_memory = VK_NULL_HANDLE;
    try {
        device_ = device;
        create_vulkan_buffer(
            physical_device, device, size,
            VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            staging_buffer, staging_memory);

        void* mapped = nullptr;
        const VkResult map_result =
            vkMapMemory(device, staging_memory, 0, size, 0, &mapped);
        if (map_result != VK_SUCCESS) {
            set_error(error, "Cannot map Vulkan staging buffer: " +
                std::string(vk_result_to_string(map_result)));
            vkDestroyBuffer(device, staging_buffer, nullptr);
            vkFreeMemory(device, staging_memory, nullptr);
            return false;
        }
        std::memcpy(mapped, data, static_cast<size_t>(size));
        vkUnmapMemory(device, staging_memory);

        if (!allocate_device_local(
                physical_device, device, size, final_usage, error)) {
            vkDestroyBuffer(device, staging_buffer, nullptr);
            vkFreeMemory(device, staging_memory, nullptr);
            return false;
        }
        if (!copy_buffer_immediate(
                device, command_pool, transfer_queue,
                staging_buffer, buffer_, size, error)) {
            vkDestroyBuffer(device, staging_buffer, nullptr);
            vkFreeMemory(device, staging_memory, nullptr);
            destroy();
            return false;
        }
    } catch (const std::exception& exception) {
        if (staging_buffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(device, staging_buffer, nullptr);
        }
        if (staging_memory != VK_NULL_HANDLE) {
            vkFreeMemory(device, staging_memory, nullptr);
        }
        destroy();
        set_error(error, exception.what());
        return false;
    }

    vkDestroyBuffer(device, staging_buffer, nullptr);
    vkFreeMemory(device, staging_memory, nullptr);
    SENTWIN_INFO("GPU buffer uploaded: {} ({} bytes)",
        debug_name ? debug_name : "Unnamed", static_cast<uint64_t>(size));
    return true;
}

void GpuBuffer::destroy() {
    if (device_ != VK_NULL_HANDLE) {
        if (buffer_ != VK_NULL_HANDLE) vkDestroyBuffer(device_, buffer_, nullptr);
        if (memory_ != VK_NULL_HANDLE) vkFreeMemory(device_, memory_, nullptr);
    }
    device_ = VK_NULL_HANDLE;
    buffer_ = VK_NULL_HANDLE;
    memory_ = VK_NULL_HANDLE;
    size_ = 0;
}

} // namespace sentwin::rhi::vulkan
