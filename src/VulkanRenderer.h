#pragma once

#include "VulkanCommon.h"
#include "VulkanContext.h"
#include "VulkanOffscreenRenderTarget.h"
#include "VulkanSwapchain.h"
#include "editor/EditorCamera.h"
#include "editor/ImGuiLayer.h"
#include "rhi/vulkan/GpuUploadQueue.h"
#include "rhi/vulkan/GpuTexture.h"
#include "rhi/vulkan/VulkanHiZPyramid.h"
#include "scene/Scene.h"

#include <glm/glm.hpp>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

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
    // x: metallic, y: roughness, z: alpha cutoff,
    // w: alpha mode (0/1/2) + 4 when double sided.
    glm::vec4 material_factors;
};

struct GpuInstanceData {
    glm::mat4 model;
    glm::mat4 normal_matrix;
    glm::vec4 base_color;
    glm::vec4 material_factors;
};

struct alignas(16) GpuOcclusionCandidate {
    glm::vec4 center_radius;
    glm::uvec4 draw_a;
    glm::uvec4 draw_b;
};

struct OcclusionPushConstants {
    glm::mat4 view_projection;
    glm::uvec4 ranges;
    glm::vec4 viewport;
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
    void create_texture_resources();
    void cleanup_texture_resources();
    bool cache_texture(
        const std::shared_ptr<nexus::assets::TextureAsset>& texture);
    VkDescriptorSet texture_descriptor(const AssetHandle& texture_ref) const;
    void create_graphics_pipeline();
    void cleanup_graphics_pipeline();
    void create_editor_grid();
    void cleanup_editor_grid();
    VkShaderModule create_shader_module(const std::vector<char>& code);
    void create_uniform_buffers();
    void cleanup_uniform_buffers();
    void create_instance_buffers();
    void cleanup_instance_buffers();
    void create_indirect_buffers();
    void cleanup_indirect_buffers();
    void create_occlusion_resources();
    void cleanup_occlusion_resources();
    void update_occlusion_descriptors();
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
        bool scene_view,
        bool draw_editor_grid);
    void record_swapchain_imgui_pass(VkCommandBuffer command_buffer, uint32_t image_index);
    bool instantiate_project_model(const std::filesystem::path& source_path);
    bool instantiate_artifact_model(
        const AssetHandle& model_ref,
        const Transform& transform,
        const std::string& instance_name);
    void process_model_uploads();
    void update_chunk_streaming();

    struct PendingModelUpload {
        ModelInstanceCreateInfo create_info;
        std::string display_name;
        std::string source_label;
        AssetHandle model_ref;
        uint64_t upload_bytes = 0;
        double cpu_load_milliseconds = 0.0;
        std::chrono::steady_clock::time_point queued_at;
        bool restore = false;
        bool cancelled = false;
        std::string error;
    };

private:
    VulkanContext* context_ = nullptr;
    VulkanSwapchain* swapchain_ = nullptr;
    GLFWwindow* window_ = nullptr;

    VkCommandPool command_pool_ = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> command_buffers_;
    std::unique_ptr<nexus::rhi::vulkan::GpuUploadQueue> gpu_upload_queue_;
    std::vector<std::unique_ptr<PendingModelUpload>> pending_model_uploads_;

    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline graphics_pipeline_ = VK_NULL_HANDLE;
    VkPipeline double_sided_pipeline_ = VK_NULL_HANDLE;
    VkPipeline blend_pipeline_ = VK_NULL_HANDLE;
    VkPipeline blend_double_sided_pipeline_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptor_set_layout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout texture_descriptor_set_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
    VkDescriptorPool texture_descriptor_pool_ = VK_NULL_HANDLE;
    std::shared_ptr<nexus::rhi::vulkan::GpuTexture> fallback_texture_;
    VkDescriptorSet fallback_texture_descriptor_ = VK_NULL_HANDLE;
    std::unordered_map<std::string,
        std::shared_ptr<nexus::rhi::vulkan::GpuTexture>> gpu_textures_;
    std::unordered_map<std::string, VkDescriptorSet> texture_descriptors_;
    std::vector<VkDescriptorSet> descriptor_sets_;
    std::vector<VkDescriptorSet> game_descriptor_sets_;
    std::vector<VkBuffer> uniform_buffers_;
    std::vector<VkDeviceMemory> uniform_buffer_memories_;
    std::vector<void*> uniform_buffers_mapped_;
    std::vector<VkBuffer> game_uniform_buffers_;
    std::vector<VkDeviceMemory> game_uniform_buffer_memories_;
    std::vector<void*> game_uniform_buffers_mapped_;
    std::vector<VkBuffer> instance_buffers_;
    std::vector<VkDeviceMemory> instance_buffer_memories_;
    std::vector<void*> instance_buffers_mapped_;
    uint32_t instance_write_cursor_ = 0;
    std::vector<VkBuffer> indirect_buffers_;
    std::vector<VkDeviceMemory> indirect_buffer_memories_;
    std::vector<void*> indirect_buffers_mapped_;
    uint32_t indirect_write_cursor_ = 0;
    std::vector<VkBuffer> occlusion_candidate_buffers_;
    std::vector<VkDeviceMemory> occlusion_candidate_memories_;
    std::vector<void*> occlusion_candidate_mapped_;
    std::vector<VkBuffer> occlusion_visibility_buffers_;
    std::vector<VkDeviceMemory> occlusion_visibility_memories_;
    uint32_t occlusion_candidate_cursor_ = 0;
    VkDescriptorSetLayout occlusion_descriptor_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool occlusion_descriptor_pool_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> scene_occlusion_descriptor_sets_;
    std::vector<VkDescriptorSet> game_occlusion_descriptor_sets_;
    VkPipelineLayout occlusion_pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline occlusion_pipeline_ = VK_NULL_HANDLE;

    EditorCamera editor_camera_;
    Scene scene_;
    std::unique_ptr<VulkanMesh> editor_grid_mesh_;
    VulkanOffscreenRenderTarget offscreen_render_target_;
    VulkanOffscreenRenderTarget game_render_target_;
    nexus::rhi::vulkan::VulkanHiZPyramid scene_hiz_;
    nexus::rhi::vulkan::VulkanHiZPyramid game_hiz_;
    glm::vec3 previous_scene_camera_position_{0.0f};
    glm::vec3 previous_game_camera_position_{0.0f};
    glm::mat4 previous_scene_view_projection_{1.0f};
    glm::mat4 previous_game_view_projection_{1.0f};
    bool scene_occlusion_history_initialized_ = false;
    bool game_occlusion_history_initialized_ = false;
    uint32_t scene_occlusion_disable_frames_ = 0;
    uint32_t game_occlusion_disable_frames_ = 0;
    ImGuiLayer imgui_layer_;
    double last_frame_time_ = 0.0;

    std::vector<VkSemaphore> image_available_semaphores_;
    std::vector<VkSemaphore> render_finished_semaphores_;
    std::vector<VkFence> in_flight_fences_;
    std::vector<VkFence> images_in_flight_;
    uint32_t current_frame_ = 0;
    bool is_drawing_ = false;
};
