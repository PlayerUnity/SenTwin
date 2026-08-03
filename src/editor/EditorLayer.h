#pragma once

#include "EditorConsole.h"
#include "EditorProjectPanel.h"
#include "EditorSelection.h"
#include "../PrimitiveMeshFactory.h"

#include <glm/glm.hpp>
#include <imgui.h>
#include <ImGuizmo.h>
#include <array>
#include <optional>
#include <string>

class Scene;
class ModelInstance;
class GameObject;
class TransformComponent;
class ModelComponent;
class MeshRendererComponent;
class CameraComponent;
class DirectionalLightComponent;

class EditorLayer {
public:
    void set_scene(Scene* scene);
    void set_scene_texture(ImTextureID texture_id);
    void set_game_texture(ImTextureID texture_id);
    void set_scene_camera_matrices(const glm::mat4& view, const glm::mat4& projection);
    void draw();

    ImVec2 scene_viewport_size() const { return scene_viewport_size_; }
    ImVec2 game_viewport_size() const { return game_viewport_size_; }
    bool scene_view_render_required() const {
        return scene_view_visible_ &&
            scene_texture_id_ != ImTextureID_Invalid &&
            scene_viewport_size_.x > 1.0f &&
            scene_viewport_size_.y > 1.0f;
    }
    bool game_view_render_required() const {
        return game_view_visible_ &&
            game_texture_id_ != ImTextureID_Invalid &&
            game_viewport_size_.x > 1.0f &&
            game_viewport_size_.y > 1.0f;
    }
    bool is_scene_viewport_hovered() const { return scene_viewport_hovered_; }
    bool is_scene_camera_input_blocked() const { return scene_camera_input_blocked_; }
    bool is_scene_hand_tool_active() const { return scene_hand_tool_active_; }
    bool hi_z_occlusion_enabled() const { return hi_z_occlusion_enabled_; }
    float scene_viewport_mouse_wheel_delta() const { return scene_viewport_mouse_wheel_delta_; }
    bool scene_focus_requested() const { return scene_focus_requested_; }
    std::optional<glm::vec3> scene_focus_position() const;
    bool editor_grid_visible() const { return editor_grid_visible_; }
    float editor_grid_base_size() const { return editor_grid_base_size_; }
    std::optional<std::filesystem::path> take_pending_model_drop();
    const GameObjectId& selected_game_object_id() const {
        return selection_.primary_id();
    }
    void set_asset_load_progress(
        bool active, float progress, std::string label);

private:
    void draw_main_menu_bar();
    void draw_dockspace();
    void setup_default_dock_layout(unsigned int dockspace_id);
    void draw_toolbar();
    void draw_viewport();
    void draw_scene_transform_toolbar();
    void draw_game_view();
    void draw_hierarchy();
    void draw_game_object_node(GameObject& object);
    void draw_model_instance_node(
        ModelInstance& instance,
        uint32_t node_index);
    void draw_inspector();
    void draw_game_object_header(GameObject& object);
    void draw_transform_component(
        GameObject& object,
        TransformComponent& component);
    void draw_model_component(
        GameObject& object,
        ModelComponent& component);
    void draw_mesh_renderer_component(
        GameObject& object,
        MeshRendererComponent& component);
    void draw_camera_component(
        GameObject& object,
        CameraComponent& component);
    void draw_directional_light_component(
        GameObject& object,
        DirectionalLightComponent& component);
    void draw_selected_object_highlight();
    void draw_transform_gizmo();
    void select_scene_object_at(const ImVec2& mouse_position);
    void draw_view_gizmo();
    void draw_project();
    void draw_console();
    bool assign_material_to_object(
        const GameObjectId& object_id,
        const std::filesystem::path& path);
    void sync_selected_material_to_scene();
    void create_primitive_object(PrimitiveMeshType type);
    void duplicate_selected_object();
    void delete_selected_object();
    void draw_new_scene_dialog();
    void request_new_scene();
    void create_named_scene();
    void save_current_scene();
    void save_scene_as();
    void open_scene_dialog();
    bool open_scene(const std::filesystem::path& path);
    GameObject* selected_game_object();
    const GameObject* selected_game_object() const;
    MeshRendererComponent* selected_mesh_renderer();
    const MeshRendererComponent* selected_mesh_renderer() const;
    ModelInstance* selected_model_instance();
    const ModelInstance* selected_model_instance() const;
    void select_game_object(const GameObjectId& id);
    void validate_selection();
    void begin_rename_game_object(const GameObject& object);

private:
    Scene* scene_ = nullptr;
    ImTextureID scene_texture_id_ = ImTextureID_Invalid;
    ImTextureID game_texture_id_ = ImTextureID_Invalid;
    EditorConsole console_;
    EditorProjectPanel project_panel_;
    glm::mat4 scene_view_matrix_{1.0f};
    glm::mat4 scene_projection_matrix_{1.0f};
    ImGuizmo::OPERATION gizmo_operation_ = ImGuizmo::TRANSLATE;
    ImGuizmo::MODE gizmo_mode_ = ImGuizmo::LOCAL;
    ImGuizmo::OPERATION active_gizmo_axis_ = ImGuizmo::ROTATE_X;
    bool has_active_gizmo_axis_ = false;
    ImVec2 scene_viewport_min_{0.0f, 0.0f};
    ImVec2 scene_viewport_size_{0.0f, 0.0f};
    ImVec2 game_viewport_size_{0.0f, 0.0f};
    bool scene_view_visible_ = false;
    bool game_view_visible_ = false;
    bool scene_viewport_hovered_ = false;
    bool scene_camera_input_blocked_ = false;
    bool scene_hand_tool_active_ = false;
    bool hi_z_occlusion_enabled_ = true;
    float scene_viewport_mouse_wheel_delta_ = 0.0f;
    bool scene_focus_requested_ = false;
    bool editor_grid_visible_ = true;
    bool play_mode_active_ = false;
    bool play_mode_paused_ = false;
    float editor_grid_base_size_ = 1.0f;
    EditorSelection selection_;
    GameObjectId renaming_game_object_id_;
    std::array<char, 128> hierarchy_rename_buffer_{};
    GameObjectId hierarchy_duplicate_request_;
    GameObjectId hierarchy_delete_request_;
    GameObjectId hierarchy_reparent_child_request_;
    GameObjectId hierarchy_reparent_parent_request_;
    bool dock_layout_initialized_ = false;
    std::optional<std::filesystem::path> pending_model_drop_;
    std::filesystem::path current_scene_path_ =
        "assets/scenes/default.nscene";
    std::array<char, 128> new_scene_name_buffer_{"New Scene"};
    bool new_scene_popup_requested_ = false;
    bool asset_load_active_ = false;
    float asset_load_progress_ = 0.0f;
    std::string asset_load_label_;
};
