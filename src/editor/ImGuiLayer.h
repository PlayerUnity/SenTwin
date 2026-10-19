#pragma once

#include "../VulkanCommon.h"
#include "../VulkanContext.h"
#include "../VulkanSwapchain.h"
#include "../rhi/vulkan/DescriptorSetRetirementQueue.h"
#include "EditorLayer.h"
#include "../core/EditorRuntimeContext.h"
#include "../core/ProjectContext.h"

namespace nexus::editor { class EditorProjectLifecycle; }

#include <glm/glm.hpp>
#include <filesystem>
#include <optional>

class Scene;

class ImGuiLayer {
public:
    void init(
        GLFWwindow* window,
        VulkanContext* context,
        VulkanSwapchain* swapchain,
        const nexus::core::EditorRuntimeContext& editor_context,
        const nexus::core::ProjectContext& project_context,
        nexus::editor::EditorProjectLifecycle* project_lifecycle = nullptr);
    void cleanup();
    void begin_project_close();

    void set_scene(
        Scene* scene,
        const std::filesystem::path& current_scene_path = {});
    void restore_editor_session();
    void set_scene_camera_matrices(const glm::mat4& view, const glm::mat4& projection);
    void set_scene_camera_speed(float speed) { editor_layer_.set_scene_camera_speed(speed); }
    void set_scene_texture(
        VkSampler sampler,
        VkImageView image_view,
        VkImageLayout image_layout);
    void retire_scene_texture(uint64_t last_use_serial);
    void set_game_texture(
        VkSampler sampler,
        VkImageView image_view,
        VkImageLayout image_layout);
    void retire_game_texture(uint64_t last_use_serial);
    void collect_retired_textures(uint64_t completed_serial);

    void recreate_vulkan_backend();
    void shutdown_vulkan_backend();
    void on_swapchain_recreated();

    void begin_frame();
    bool update_play_runtime(float delta_time) {
        return editor_layer_.update_play_runtime(delta_time);
    }
    void end_frame();
    void render(VkCommandBuffer command_buffer);

    ImVec2 scene_viewport_size() const;
    ImVec2 game_viewport_size() const;
    void set_view_texture_sizes(ImVec2 scene_size, ImVec2 game_size) {
        editor_layer_.set_view_texture_sizes(scene_size, game_size);
    }
    bool scene_view_render_required() const;
    bool game_view_render_required() const;
    bool is_scene_viewport_hovered() const;
    bool is_scene_camera_input_blocked() const;
    bool is_scene_hand_tool_active() const;
    bool hi_z_occlusion_enabled() const;
    float scene_viewport_mouse_wheel_delta() const;
    bool scene_focus_requested() const;
    std::optional<glm::vec3> scene_focus_position() const;
    float scene_focus_radius() const;
    bool editor_grid_visible() const;
    float editor_grid_base_size() const;
    std::optional<std::filesystem::path> take_pending_model_drop();
    const GameObjectId& selected_game_object_id() const {
        return editor_layer_.selected_game_object_id();
    }
    uint32_t selected_model_node_index() const {
        return editor_layer_.selected_model_node_index();
    }
    std::optional<nexus::scene::SceneRestoreNotification>
        take_scene_restore_notification() {
        return editor_layer_.take_scene_restore_notification();
    }
    void set_asset_load_progress(
        bool active, float progress, std::string label);
    void set_runtime_background_tasks(
        std::vector<nexus::editor::EditorTaskViewModel> tasks);
    void set_status_metrics(nexus::editor::EditorStatusMetrics metrics) {
        editor_layer_.set_status_metrics(std::move(metrics));
    }
    void set_asset_preview_bridge(
        EditorProjectPanel::AssetPreviewQuery query,
        EditorProjectPanel::AssetPreviewTextureResolver texture_resolver,
        std::uint64_t project_lifecycle_operation_token) {
        editor_layer_.set_asset_preview_bridge(
            std::move(query), std::move(texture_resolver),
            project_lifecycle_operation_token);
    }
    void set_asset_preview_gpu_consumer(
        nexus::editor::preview::AssetPreviewApplicationSession::GpuConsumer consumer) {
        editor_layer_.set_asset_preview_gpu_consumer(std::move(consumer));
    }
    bool request_close() { return editor_layer_.request_close(); }
    bool ui_diagnostics_enabled() const { return editor_layer_.ui_diagnostics_enabled(); }
    void set_ui_diagnostics(nexus::runtime::ui::UiVisibilityDiagnostics value) { editor_layer_.set_ui_diagnostics(value); }
    nexus::editor::preview::AssetPreviewApplicationSession& asset_preview_session() { return editor_layer_.asset_preview_session(); }
    uint64_t register_preview_texture(VkSampler sampler, VkImageView view);
    void remove_preview_texture(uint64_t descriptor);
    bool take_close_confirmed() {
        return editor_layer_.take_close_confirmed();
    }
    std::optional<nexus::editor::EditorSceneCameraSession>
        restored_scene_camera() const;
    void update_session_scene_camera(
        const glm::vec3& position,
        float yaw_radians,
        float pitch_radians);

private:
    static void glfw_file_drop_callback(GLFWwindow* window,int count,const char** paths);
    GLFWdropfun previous_file_drop_callback_ = nullptr;
    bool file_drop_installed_ = false;
    void create_descriptor_pool();
    void init_vulkan_backend();
    void clear_scene_texture();
    void clear_game_texture();

private:
    GLFWwindow* window_ = nullptr;
    VulkanContext* context_ = nullptr;
    VulkanSwapchain* swapchain_ = nullptr;

    VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
    VkDescriptorSet scene_texture_descriptor_ = VK_NULL_HANDLE;
    VkDescriptorSet game_texture_descriptor_ = VK_NULL_HANDLE;
    nexus::rhi::vulkan::DescriptorSetRetirementQueue
        retired_scene_textures_;
    nexus::rhi::vulkan::DescriptorSetRetirementQueue
        retired_game_textures_;
    EditorLayer editor_layer_;
    nexus::core::ProjectContext project_context_;
    nexus::editor::EditorSessionState session_state_;
    bool context_initialized_ = false;
    bool vulkan_backend_initialized_ = false;
};
