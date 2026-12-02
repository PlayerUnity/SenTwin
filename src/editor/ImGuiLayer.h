#pragma once

#include "../VulkanCommon.h"
#include "../VulkanContext.h"
#include "../VulkanSwapchain.h"
#include "../rhi/vulkan/ViewDisplayBinding.h"
#include "EditorSceneSession.h"
#include "EditorTaskViewModel.h"
#include "../core/FrameDiagnosticsResources.h"
#include "preview/AssetPreviewTypes.h"
#include "../scene/GameObjectId.h"
#include "../scene/SpotShadowStatus.h"
#include "../scene/PointShadowStatus.h"
#include "../scene/SceneRestoreNotification.h"
#include "../runtime/ui/UIVisibilityDiagnostics.h"
#include <imgui.h>
#include <array>
#include <memory>
#include <functional>
#include <string>
#include <vector>
#include "../core/EditorRuntimeContext.h"
#include "../core/ProjectContext.h"

namespace sentwin::editor { class EditorProjectLifecycle; }

#include <glm/glm.hpp>
#include <filesystem>
#include <optional>

class Scene;
class EditorLayer;
namespace sentwin::tests { class ResourceMaintenanceAcceptance; }
namespace sentwin::editor::preview { class AssetPreviewApplicationSession; }

class ImGuiLayer {
    friend class sentwin::tests::ResourceMaintenanceAcceptance;
public:
    ImGuiLayer();
    ~ImGuiLayer();
    ImGuiLayer(const ImGuiLayer&) = delete;
    ImGuiLayer& operator=(const ImGuiLayer&) = delete;
    void init(
        GLFWwindow* window,
        VulkanContext* context,
        VulkanSwapchain* swapchain,
        const sentwin::core::EditorRuntimeContext& editor_context,
        const sentwin::core::ProjectContext& project_context,
        sentwin::editor::EditorProjectLifecycle* project_lifecycle = nullptr);
    void cleanup();
    void begin_project_close();

    void set_scene(
        Scene* scene,
        const std::filesystem::path& current_scene_path = {});
    void restore_editor_session();
    void set_scene_camera_matrices(const glm::mat4& view, const glm::mat4& projection);
    void set_scene_camera_speed(float speed);
    sentwin::rhi::vulkan::ViewDisplayBinding prepare_view_texture(const sentwin::rhi::vulkan::ViewDisplaySource&);
    void discard_view_texture(sentwin::rhi::vulkan::ViewDisplayBinding&);
    void publish_view_texture_after_gpu_completion(const sentwin::rhi::vulkan::ViewDisplaySource& current,
        sentwin::rhi::vulkan::ViewDisplayBinding& prepared);

    void recreate_vulkan_backend();
    void shutdown_vulkan_backend();
    void on_swapchain_recreated();

    void begin_frame();
    bool update_play_runtime(float delta_time);
    void end_frame();
    void render(VkCommandBuffer command_buffer,
        const sentwin::rhi::vulkan::RecordedViewDisplay& scene,
        const sentwin::rhi::vulkan::RecordedViewDisplay& game);

    ImVec2 scene_viewport_size() const;
    ImVec2 game_viewport_size() const;
    void set_game_query_output(ImVec2 extent, bool ready);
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
    std::optional<float> scene_exposure_override() const;
    std::optional<std::filesystem::path> take_pending_model_drop();
    const GameObjectId& selected_game_object_id() const;
    uint32_t selected_model_node_index() const;
    std::optional<sentwin::scene::SceneRestoreNotification>
        take_scene_restore_notification();
    void set_asset_load_progress(
        bool active, float progress, std::string label);
    void set_runtime_background_tasks(
        std::vector<sentwin::editor::EditorTaskViewModel> tasks);
    void set_status_metrics(sentwin::editor::EditorStatusMetrics metrics);
    void tick_profiler(const std::filesystem::path&,const std::function<sentwin::core::diagnostics::ResourceSample()>&);
    void set_environment_status(uint64_t scope,uint64_t lifetime,const std::string& uuid,const char* state,const std::string& reason,bool previous);
    void set_spot_shadow_query(sentwin::scene::SpotShadowInspectorQuery query);
    void set_point_shadow_query(sentwin::scene::PointShadowInspectorQuery query);
    std::optional<std::pair<uint64_t,std::string>> take_environment_retry();
    void set_asset_preview_bridge(
        sentwin::editor::preview::AssetPreviewQuery query,
        sentwin::editor::preview::AssetPreviewTextureResolver texture_resolver,
        std::uint64_t project_lifecycle_operation_token);
    void set_asset_preview_gpu_consumer(
        sentwin::editor::preview::AssetPreviewGpuConsumer consumer);
    bool request_close();
    bool ui_diagnostics_enabled() const;
    void set_ui_diagnostics(sentwin::runtime::ui::UiVisibilityDiagnostics value);
    sentwin::editor::preview::AssetPreviewApplicationSession& asset_preview_session();
    uint64_t register_preview_texture(VkSampler sampler, VkImageView view,VkImageLayout layout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    void remove_preview_texture(uint64_t descriptor);
    bool take_close_confirmed();
    std::optional<sentwin::editor::EditorSceneCameraSession>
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
    void set_editor_view_texture(sentwin::rhi::vulkan::RenderView, const sentwin::rhi::vulkan::ViewDisplayBinding&);
    void clear_view_texture(sentwin::rhi::vulkan::RenderView);

private:
    GLFWwindow* window_ = nullptr;
    VulkanContext* context_ = nullptr;
    VulkanSwapchain* swapchain_ = nullptr;

    VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
    std::array<sentwin::rhi::vulkan::ViewDisplayBinding, 2> view_textures_;
    bool view_output_mismatch_reported_ = false;
    // Compile firewall: one editor host, constructed at the original owner construction point.
    std::unique_ptr<EditorLayer> editor_layer_;
    sentwin::core::ProjectContext project_context_;
    sentwin::editor::EditorSessionState session_state_;
    bool context_initialized_ = false;
    bool vulkan_backend_initialized_ = false;
};
