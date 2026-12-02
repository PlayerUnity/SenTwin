#pragma once

#include "VulkanCommon.h"

struct Vertex {
    float position[3];
    float color[3];
    float normal[3];
    float texcoord0[2];
    float texcoord1[2];
};

static_assert(
    sizeof(Vertex) == sizeof(float) * 13,
    "GPU Vertex layout must contain position, color, normal, Texcoord0 and Texcoord1 without padding");

class VulkanMesh {
public:
    void create(
        VkPhysicalDevice physical_device,
        VkDevice device,
        const std::vector<Vertex>& vertices,
        const std::vector<uint16_t>& indices);
    void destroy();

    void bind(VkCommandBuffer command_buffer) const;
    void draw(VkCommandBuffer command_buffer) const;

    uint32_t index_count() const;
    VkBuffer vertex_buffer() const { return vertex_buffer_; }
    VkBuffer index_buffer() const { return index_buffer_; }
    uint64_t resource_identity() const { return resource_identity_; }
    bool binding_ready() const {
        return vertex_buffer_ != VK_NULL_HANDLE &&
            index_buffer_ != VK_NULL_HANDLE && index_count() != 0;
    }

private:
    void create_vertex_buffer();
    void create_index_buffer();

private:
    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    uint64_t resource_identity_=0;
    VkDevice device_ = VK_NULL_HANDLE;

    std::vector<Vertex> vertices_;
    std::vector<uint16_t> indices_;

    VkBuffer vertex_buffer_ = VK_NULL_HANDLE;
    VkDeviceMemory vertex_buffer_memory_ = VK_NULL_HANDLE;
    VkBuffer index_buffer_ = VK_NULL_HANDLE;
    VkDeviceMemory index_buffer_memory_ = VK_NULL_HANDLE;
};
