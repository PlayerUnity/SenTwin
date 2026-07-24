#pragma once

#include "../VulkanCommon.h"
#include "../VulkanContext.h"
#include "../VulkanSwapchain.h"
#include "EditorLayer.h"

#include <glm/glm.hpp>
#include <filesystem>
#include <optional>

class Scene;

class ImGuiLayer {
public:
    void init(GLFWwindow* window, VulkanContext* context, VulkanSwapchain* swapchain);
    void cleanup();

    void set_scene(Scene* scene);
    void set_scene_camera_matrices(const glm::mat4& view, const glm::mat4& projection);
    void set_scene_texture(
        VkSampler sampler,
        VkImageView image_view,
        VkImageLayout image_layout);
    void clear_scene_texture();
    void set_game_texture(
        VkSampler sampler,
        VkImageView image_view,
        VkImageLayout image_layout);
    void clear_game_texture();

    void recreate_vulkan_backend();
    void shutdown_vulkan_backend();
    void on_swapchain_recreated();

    void begin_frame();
    void end_frame();
    void render(VkCommandBuffer command_buffer);

    ImVec2 scene_viewport_size() const;
    ImVec2 game_viewport_size() const;
    bool is_scene_viewport_hovered() const;
    bool is_scene_camera_input_blocked() const;
    float scene_viewport_mouse_wheel_delta() const;
    bool scene_focus_requested() const;
    std::optional<glm::vec3> scene_focus_position() const;
    bool editor_grid_visible() const;
    float editor_grid_base_size() const;
    std::optional<std::filesystem::path> take_pending_model_drop();

private:
    void create_descriptor_pool();
    void init_vulkan_backend();

private:
    GLFWwindow* window_ = nullptr;
    VulkanContext* context_ = nullptr;
    VulkanSwapchain* swapchain_ = nullptr;

    VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
    VkDescriptorSet scene_texture_descriptor_ = VK_NULL_HANDLE;
    VkDescriptorSet game_texture_descriptor_ = VK_NULL_HANDLE;
    EditorLayer editor_layer_;
    bool context_initialized_ = false;
    bool vulkan_backend_initialized_ = false;
};
