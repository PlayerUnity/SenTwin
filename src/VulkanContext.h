#pragma once

#include "VulkanCommon.h"

class VulkanContext {
    friend struct RuntimeUIRenderPassTestFixture; // GPU test supplies owned device handles, never a fake renderer.
public:
    void init(GLFWwindow* window, const char* application_name = "Nexus Editor");
    void cleanup();

    QueueFamilyIndices find_queue_families(VkPhysicalDevice device) const;
    SwapchainSupportDetails query_swapchain_support(VkPhysicalDevice device) const;

    VkInstance instance() const { return instance_; }
    VkSurfaceKHR surface() const { return surface_; }
    VkPhysicalDevice physical_device() const { return physical_device_; }
    VkDevice device() const { return device_; }
    VkQueue graphics_queue() const { return graphics_queue_; }
    VkQueue present_queue() const { return present_queue_; }
    bool timeline_semaphore_enabled() const {
        return timeline_semaphore_enabled_;
    }
    bool multi_draw_indirect_supported() const {
        return multi_draw_indirect_supported_;
    }
    bool multi_draw_indirect_enabled() const {
        return multi_draw_indirect_enabled_;
    }
    bool draw_indirect_count_supported() const {
        return draw_indirect_count_supported_;
    }
    bool draw_indirect_count_enabled() const {
        return draw_indirect_count_enabled_;
    }
    bool draw_indirect_count_uses_khr() const {
        return draw_indirect_count_uses_khr_;
    }

private:
    void create_instance();
    void create_surface();
    void print_available_gpus();
    bool check_device_extension_support(VkPhysicalDevice device) const;
    bool is_device_suitable(VkPhysicalDevice device) const;
    void pick_physical_device();
    void create_logical_device();
    bool is_validation_layer_available(const char* layer_name) const;

private:
    GLFWwindow* window_ = nullptr;
    const char* application_name_ = "Nexus Editor";
    VkInstance instance_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphics_queue_ = VK_NULL_HANDLE;
    VkQueue present_queue_ = VK_NULL_HANDLE;
    bool timeline_semaphore_enabled_ = false;
    bool multi_draw_indirect_supported_ = false;
    bool multi_draw_indirect_enabled_ = false;
    bool draw_indirect_count_supported_ = false;
    bool draw_indirect_count_enabled_ = false;
    bool draw_indirect_count_uses_khr_ = false;
};
