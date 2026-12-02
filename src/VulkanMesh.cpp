#include "VulkanMesh.h"

#include "VulkanBufferUtils.h"
#include "core/Log.h"

#include <cstring>
#include <atomic>

void VulkanMesh::create(
    VkPhysicalDevice physical_device,
    VkDevice device,
    const std::vector<Vertex>& vertices,
    const std::vector<uint16_t>& indices) {
    static std::atomic<uint64_t> next_identity{0};
    resource_identity_=++next_identity;
    physical_device_ = physical_device;
    device_ = device;
    vertices_ = vertices;
    indices_ = indices;
    create_vertex_buffer();
    create_index_buffer();
}

void VulkanMesh::destroy() {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }

    if (index_buffer_ != VK_NULL_HANDLE) {
        vkDestroyBuffer(device_, index_buffer_, nullptr);
        index_buffer_ = VK_NULL_HANDLE;
    }

    if (index_buffer_memory_ != VK_NULL_HANDLE) {
        vkFreeMemory(device_, index_buffer_memory_, nullptr);
        index_buffer_memory_ = VK_NULL_HANDLE;
    }

    if (vertex_buffer_ != VK_NULL_HANDLE) {
        vkDestroyBuffer(device_, vertex_buffer_, nullptr);
        vertex_buffer_ = VK_NULL_HANDLE;
    }

    if (vertex_buffer_memory_ != VK_NULL_HANDLE) {
        vkFreeMemory(device_, vertex_buffer_memory_, nullptr);
        vertex_buffer_memory_ = VK_NULL_HANDLE;
    }

    vertices_.clear();
    indices_.clear();
    physical_device_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
}

void VulkanMesh::bind(VkCommandBuffer command_buffer) const {
    VkBuffer vertex_buffers[] = {
        vertex_buffer_
    };
    VkDeviceSize offsets[] = {
        0
    };

    vkCmdBindVertexBuffers(command_buffer, 0, 1, vertex_buffers, offsets);
    vkCmdBindIndexBuffer(command_buffer, index_buffer_, 0, VK_INDEX_TYPE_UINT16);
}

void VulkanMesh::draw(VkCommandBuffer command_buffer) const {
    vkCmdDrawIndexed(command_buffer, index_count(), 1, 0, 0, 0);
}

uint32_t VulkanMesh::index_count() const {
    return static_cast<uint32_t>(indices_.size());
}

void VulkanMesh::create_vertex_buffer() {
    VkDeviceSize buffer_size = sizeof(vertices_[0]) * vertices_.size();

    create_vulkan_buffer(
        physical_device_,
        device_,
        buffer_size,
        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
        vertex_buffer_,
        vertex_buffer_memory_);

    void* data = nullptr;
    check_vk(vkMapMemory(device_, vertex_buffer_memory_, 0, buffer_size, 0, &data),
        "Failed to map Vulkan vertex buffer memory");

    std::memcpy(data, vertices_.data(), static_cast<size_t>(buffer_size));
    vkUnmapMemory(device_, vertex_buffer_memory_);

    SENTWIN_INFO("Vertex buffer created successfully");
}

void VulkanMesh::create_index_buffer() {
    VkDeviceSize buffer_size = sizeof(indices_[0]) * indices_.size();

    create_vulkan_buffer(
        physical_device_,
        device_,
        buffer_size,
        VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
        index_buffer_,
        index_buffer_memory_);

    void* data = nullptr;
    check_vk(vkMapMemory(device_, index_buffer_memory_, 0, buffer_size, 0, &data),
        "Failed to map Vulkan index buffer memory");

    std::memcpy(data, indices_.data(), static_cast<size_t>(buffer_size));
    vkUnmapMemory(device_, index_buffer_memory_);

    SENTWIN_INFO("Index buffer created successfully");
}
