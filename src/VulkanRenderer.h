#pragma once

#include "VulkanCommon.h"
#include "VulkanContext.h"
#include "VulkanOffscreenRenderTarget.h"
#include "VulkanSwapchain.h"
#include "editor/EditorCamera.h"
#include "editor/ImGuiLayer.h"
#include "scene/Scene.h"

#include <glm/glm.hpp>
#include <memory>

struct UniformBufferObject {
    glm::mat4 view;
    glm::mat4 projection;
    glm::vec4 light_direction;
    glm::vec4 light_color;
};

struct PushConstantObject {
    glm::mat4 model;
    glm::mat4 normal_matrix;
    glm::vec4 base_color;
};

class VulkanRenderer {
public:
    void init(GLFWwindow* window, VulkanContext* context, VulkanSwapchain* swapchain);
    void cleanup();
    void draw_frame(bool& framebuffer_resized);
    void recreate_swapchain();

private:
    void create_command_pool();
    void create_command_buffers();
    void create_sync_objects();
    void create_render_finished_semaphores();
    void cleanup_render_finished_semaphores();
    void create_descriptor_set_layout();
    void create_graphics_pipeline();
    void cleanup_graphics_pipeline();
    void create_editor_grid();
    void cleanup_editor_grid();
    VkShaderModule create_shader_module(const std::vector<char>& code);
    void create_uniform_buffers();
    void cleanup_uniform_buffers();
    void create_descriptor_pool();
    void cleanup_descriptor_pool();
    void create_descriptor_sets();
    void update_uniform_buffer(uint32_t image_index);
    void resize_offscreen_render_target_if_needed();
    void resize_game_render_target_if_needed();
    void update_camera_uniform_buffers(uint32_t image_index);
    void create_camera_uniform_buffers(
        std::vector<VkBuffer>& buffers,
        std::vector<VkDeviceMemory>& memories,
        std::vector<void*>& mapped);
    void cleanup_camera_uniform_buffers(
        std::vector<VkBuffer>& buffers,
        std::vector<VkDeviceMemory>& memories,
        std::vector<void*>& mapped);
    void create_camera_descriptor_sets(
        std::vector<VkDescriptorSet>& descriptor_sets,
        const std::vector<VkBuffer>& buffers);
    void free_command_buffers();
    void record_command_buffer(VkCommandBuffer command_buffer, uint32_t image_index);
    void record_scene_view_pass(VkCommandBuffer command_buffer, uint32_t image_index);
    void record_game_view_pass(VkCommandBuffer command_buffer, uint32_t image_index);
    void record_scene_objects_pass(
        VkCommandBuffer command_buffer,
        uint32_t image_index,
        VulkanOffscreenRenderTarget& render_target,
        VkDescriptorSet descriptor_set,
        bool draw_editor_grid);
    void record_swapchain_imgui_pass(VkCommandBuffer command_buffer, uint32_t image_index);

private:
    VulkanContext* context_ = nullptr;
    VulkanSwapchain* swapchain_ = nullptr;
    GLFWwindow* window_ = nullptr;

    VkCommandPool command_pool_ = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> command_buffers_;

    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline graphics_pipeline_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptor_set_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> descriptor_sets_;
    std::vector<VkDescriptorSet> game_descriptor_sets_;
    std::vector<VkBuffer> uniform_buffers_;
    std::vector<VkDeviceMemory> uniform_buffer_memories_;
    std::vector<void*> uniform_buffers_mapped_;
    std::vector<VkBuffer> game_uniform_buffers_;
    std::vector<VkDeviceMemory> game_uniform_buffer_memories_;
    std::vector<void*> game_uniform_buffers_mapped_;

    EditorCamera editor_camera_;
    Scene scene_;
    std::unique_ptr<VulkanMesh> editor_grid_mesh_;
    VulkanOffscreenRenderTarget offscreen_render_target_;
    VulkanOffscreenRenderTarget game_render_target_;
    ImGuiLayer imgui_layer_;
    double last_frame_time_ = 0.0;

    std::vector<VkSemaphore> image_available_semaphores_;
    std::vector<VkSemaphore> render_finished_semaphores_;
    std::vector<VkFence> in_flight_fences_;
    std::vector<VkFence> images_in_flight_;
    uint32_t current_frame_ = 0;
    bool is_drawing_ = false;
};
