#pragma once

#include "../../VulkanCommon.h"

namespace sentwin::rhi::vulkan {

class GpuBuffer {
public:
    GpuBuffer() = default;
    ~GpuBuffer();

    GpuBuffer(const GpuBuffer&) = delete;
    GpuBuffer& operator=(const GpuBuffer&) = delete;

    bool allocate_device_local(
        VkPhysicalDevice physical_device,
        VkDevice device,
        VkDeviceSize size,
        VkBufferUsageFlags final_usage,
        std::string* error = nullptr);
    bool upload_device_local(
        VkPhysicalDevice physical_device,
        VkDevice device,
        VkCommandPool command_pool,
        VkQueue transfer_queue,
        const void* data,
        VkDeviceSize size,
        VkBufferUsageFlags final_usage,
        const char* debug_name,
        std::string* error = nullptr);
    void destroy();

    VkBuffer handle() const { return buffer_; }
    VkDeviceSize size() const { return size_; }
    bool valid() const { return buffer_ != VK_NULL_HANDLE; }

private:
    VkDevice device_ = VK_NULL_HANDLE;
    VkBuffer buffer_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkDeviceSize size_ = 0;
};

} // namespace sentwin::rhi::vulkan
