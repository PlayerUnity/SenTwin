#pragma once

#include "VulkanCommon.h"

uint32_t find_vulkan_memory_type(
    VkPhysicalDevice physical_device,
    uint32_t type_filter,
    VkMemoryPropertyFlags properties);

void create_vulkan_buffer(
    VkPhysicalDevice physical_device,
    VkDevice device,
    VkDeviceSize size,
    VkBufferUsageFlags usage,
    VkMemoryPropertyFlags properties,
    VkBuffer& buffer,
    VkDeviceMemory& buffer_memory);

VkFormat find_supported_vulkan_format(
    VkPhysicalDevice physical_device,
    const std::vector<VkFormat>& candidates,
    VkImageTiling tiling,
    VkFormatFeatureFlags features);

void create_vulkan_image(
    VkPhysicalDevice physical_device,
    VkDevice device,
    uint32_t width,
    uint32_t height,
    VkFormat format,
    VkImageTiling tiling,
    VkImageUsageFlags usage,
    VkMemoryPropertyFlags properties,
    VkImage& image,
    VkDeviceMemory& image_memory,
    uint32_t mip_levels = 1,
    uint32_t array_layers = 1,
    VkImageCreateFlags flags = 0,
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT);

VkImageView create_vulkan_image_view(
    VkDevice device,
    VkImage image,
    VkFormat format,
    VkImageAspectFlags aspect_flags,
    uint32_t mip_levels = 1,
    uint32_t array_layers = 1,
    VkImageViewType view_type = VK_IMAGE_VIEW_TYPE_2D);
