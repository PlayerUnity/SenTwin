#pragma once

#include "EditorConsole.h"
#include "EditorProjectPanel.h"
#include "../PrimitiveMeshFactory.h"

#include <glm/glm.hpp>
#include <imgui.h>
#include <ImGuizmo.h>
#include <optional>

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
    float scene_viewport_mouse_wheel_delta() const { return scene_viewport_mouse_wheel_delta_; }
    bool scene_focus_requested() const { return scene_focus_requested_; }
    std::optional<glm::vec3> scene_focus_position() const;

private:
    void draw_main_menu_bar();
    void draw_dockspace();
    void setup_default_dock_layout(unsigned int dockspace_id);
    void draw_toolbar();
    void draw_viewport();
    void draw_game_view();
    void draw_hierarchy();
    void draw_inspector();
    void draw_transform_gizmo();
    void draw_project();
    void draw_console();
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
    float scene_viewport_mouse_wheel_delta_ = 0.0f;
    bool scene_focus_requested_ = false;
    int selected_object_index_ = 0;
    bool dock_layout_initialized_ = false;
};
