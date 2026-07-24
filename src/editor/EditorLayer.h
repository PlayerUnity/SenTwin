#pragma once

#include "EditorConsole.h"
#include "EditorProjectPanel.h"
#include "../PrimitiveMeshFactory.h"

#include <glm/glm.hpp>
#include <imgui.h>
#include <ImGuizmo.h>
#include <optional>
#include <string>

class Scene;

class EditorLayer {
public:
    void set_scene(Scene* scene);
    void set_scene_texture(ImTextureID texture_id);
    void set_game_texture(ImTextureID texture_id);
    void set_scene_camera_matrices(const glm::mat4& view, const glm::mat4& projection);
    void draw();

    ImVec2 scene_viewport_size() const { return scene_viewport_size_; }
    ImVec2 game_viewport_size() const { return game_viewport_size_; }
    bool is_scene_viewport_hovered() const { return scene_viewport_hovered_; }
    bool is_scene_camera_input_blocked() const { return scene_camera_input_blocked_; }
    float scene_viewport_mouse_wheel_delta() const { return scene_viewport_mouse_wheel_delta_; }
    bool scene_focus_requested() const { return scene_focus_requested_; }
    std::optional<glm::vec3> scene_focus_position() const;
    bool editor_grid_visible() const { return editor_grid_visible_; }
    float editor_grid_base_size() const { return editor_grid_base_size_; }
    std::optional<std::filesystem::path> take_pending_model_drop();

private:
    void draw_main_menu_bar();
    void draw_dockspace();
    void setup_default_dock_layout(unsigned int dockspace_id);
    void draw_toolbar();
    void draw_viewport();
    void draw_scene_transform_toolbar();
    void draw_game_view();
    void draw_hierarchy();
    void draw_inspector();
    void draw_selected_object_highlight();
    void draw_transform_gizmo();
    void draw_view_gizmo();
    void draw_project();
    void draw_console();
    bool assign_material_to_object(size_t object_index, const std::filesystem::path& path);
    void sync_selected_material_to_scene();
    void create_primitive_object(PrimitiveMeshType type);
    void duplicate_selected_object();
    void delete_selected_object();
    void save_default_scene();
    void load_default_scene();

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
    bool scene_viewport_hovered_ = false;
    bool scene_camera_input_blocked_ = false;
    float scene_viewport_mouse_wheel_delta_ = 0.0f;
    bool scene_focus_requested_ = false;
    bool editor_grid_visible_ = true;
    bool play_mode_active_ = false;
    bool play_mode_paused_ = false;
    float editor_grid_base_size_ = 1.0f;
    int selected_object_index_ = 0;
    bool dock_layout_initialized_ = false;
    std::optional<std::filesystem::path> pending_model_drop_;
};
