#pragma once

#include "EditorConsole.h"
#include "EditorProjectPanel.h"
#include "EditorSelection.h"
#include "EditorCommandStack.h"
#include "EditorTransaction.h"
#include "TransformCommand.h"
#include "GameObjectPropertyCommands.h"
#include "CreateGameObjectCommand.h"
#include "EditorBackgroundTasksPanel.h"
#include "../PrimitiveMeshFactory.h"
#include "../assets/core/AssetBounds.h"
#include "../core/EditorRuntimeContext.h"
#include "../core/ProjectContext.h"

#include <glm/glm.hpp>
#include <imgui.h>
#include <ImGuizmo.h>
#include <array>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <deque>

class Scene;
class ModelInstance;
class GameObject;
class TransformComponent;
class ModelComponent;
class MeshRendererComponent;
class CameraComponent;
class DirectionalLightComponent;

#include "EditorSceneDocumentState.h"
#include "EditorSceneSession.h"

class EditorLayer :
    private nexus::editor::ITransformCommandTargetResolver,
    private nexus::editor::IGameObjectPropertyCommandTargetResolver,
    private nexus::editor::ICreateGameObjectCommandTargetResolver {
public:
    void set_contexts(
        const nexus::core::EditorRuntimeContext& editor_context,
        const nexus::core::ProjectContext& project_context);
    void set_scene(
        Scene* scene,
        const std::filesystem::path& current_scene_path = {});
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
    float scene_focus_radius() const { return scene_focus_radius_; }
    bool editor_grid_visible() const { return editor_grid_visible_; }
    float editor_grid_base_size() const { return editor_grid_base_size_; }
    std::optional<std::filesystem::path> take_pending_model_drop();
    const GameObjectId& selected_game_object_id() const {
        return selection_.primary_id();
    }
    void set_asset_load_progress(
        bool active, float progress, std::string label);
    void set_runtime_background_tasks(
        std::vector<nexus::editor::EditorTaskViewModel> tasks);
    void set_status_metrics(nexus::editor::EditorStatusMetrics metrics);
    bool request_close();
    bool take_close_confirmed();
    void begin_project_close();
    void restore_editor_session(
        const nexus::editor::EditorSessionState& state);
    void capture_editor_session(
        nexus::editor::EditorSessionState& state) const;

private:
    void draw_main_menu_bar();
    void process_scene_shortcuts();
    void draw_dockspace();
    void setup_default_dock_layout(unsigned int dockspace_id);
    void draw_toolbar();
    void draw_viewport();
    void draw_scene_transform_toolbar();
    std::optional<Aabb> selected_scene_bounds() const;
    std::optional<Aabb> active_scene_bounds() const;
    void draw_game_view();
    void draw_hierarchy();
    void draw_game_object_node(GameObject& object);
    void draw_model_instance_node(
        ModelInstance& instance,
        uint32_t node_index);
    void rebuild_hierarchy_filter();
    bool hierarchy_object_visible(const GameObjectId& id) const;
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
    void draw_missing_asset_warning(
        const char* asset_type,
        const std::string& uuid,
        const char* fallback);
    void draw_selected_object_highlight();
    void draw_transform_gizmo();
    void commit_gizmo_edit_transaction();
    void process_inspector_transform_item(
        GameObject& object,
        const Transform& before_frame,
        const Transform& candidate,
        nexus::editor::TransformCommandOperation operation,
        bool value_changed);
    void reset_selected_transform(GameObject& object);
    void process_inspector_name_item(
        GameObject& object,
        const std::string& before_frame,
        const std::string& candidate,
        bool value_changed);
    void set_game_object_active_with_command(
        GameObject& object,
        bool active);
    void rename_game_object_with_command(
        GameObject& object,
        const std::string& name);
    void undo_editor_command();
    void redo_editor_command();
    std::string command_scene_id() const;
    nexus::editor::EditorCommandContext command_context();
    void reset_command_scope();
    nexus::editor::EditorCommandResult apply_transform(
        const GameObjectId& game_object_id,
        const Transform& transform) override;
    nexus::editor::EditorCommandResult rename_game_object(
        const GameObjectId& game_object_id,
        const std::string& name) override;
    nexus::editor::EditorCommandResult set_game_object_active(
        const GameObjectId& game_object_id,
        bool active) override;
    nexus::editor::EditorCommandResult restore_game_object(
        const GameObjectSnapshot& snapshot) override;
    nexus::editor::EditorCommandResult remove_created_game_object(
        const GameObjectId& game_object_id,
        GameObjectSnapshot& removed_snapshot) override;
    bool game_object_exists(
        const GameObjectId& game_object_id) const override;
    void select_game_object_after_command(
        const GameObjectId& game_object_id) override;
    void select_scene_object_at(const ImVec2& mouse_position);
    void draw_view_gizmo();
    void draw_project();
    void draw_console();
    void draw_project_diagnostics();
    void open_project_directory(const std::filesystem::path& path) const;
    std::vector<nexus::editor::EditorTaskViewModel> background_tasks() const;
    void open_trace_log_directory() const;
    bool assign_material_to_object(
        const GameObjectId& object_id,
        const std::filesystem::path& path);
    void sync_selected_material_to_scene();
    void create_primitive_object(PrimitiveMeshType type);
    void create_game_object_from_snapshot(GameObjectSnapshot snapshot);
    void duplicate_selected_object();
    void delete_selected_object();
    void draw_new_scene_dialog();
    void draw_unsaved_scene_dialog();
    void request_scene_action_open(
        const std::filesystem::path& path);
    void continue_pending_scene_action();
    uint64_t scene_state_fingerprint() const;
    void mark_scene_saved();
    void remember_current_scene();
    void handle_project_scene_event(const ProjectAssetEvent& event);
    void detach_missing_current_scene_file();
    bool scene_modified() const;
    void request_new_scene();
    void create_named_scene();
    bool save_current_scene();
    bool save_scene_as();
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
    enum class HierarchyComponentFilter : uint8_t {
        All,
        Transform,
        MeshRenderer,
        Model,
        Camera,
        DirectionalLight,
    };
    enum class PendingSceneAction : uint8_t {
        None,
        New,
        Open,
        Close,
    };
    Scene* scene_ = nullptr;
    nexus::core::EditorRuntimeContext editor_context_{};
    nexus::core::ProjectContext project_context_{};
    ImTextureID scene_texture_id_ = ImTextureID_Invalid;
    ImTextureID game_texture_id_ = ImTextureID_Invalid;
    EditorConsole console_;
    nexus::editor::EditorBackgroundTasksPanel background_tasks_panel_;
    std::vector<nexus::editor::EditorTaskViewModel> runtime_background_tasks_;
    nexus::editor::EditorTaskHistory task_history_;
    nexus::editor::EditorStatusMetrics status_metrics_;
    bool background_tasks_open_ = true;
    bool project_diagnostics_open_ = false;
    std::string project_diagnostics_status_;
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
    bool scene_frame_all_requested_ = false;
    mutable float scene_focus_radius_ = 1.0f;
    bool editor_grid_visible_ = true;
    bool editor_snap_enabled_ = false;
    float editor_move_snap_ = 1.0f;
    float editor_rotate_snap_degrees_ = 15.0f;
    float editor_scale_snap_ = 0.1f;
    ImVec2 scene_toolbar_min_{0.0f, 0.0f};
    ImVec2 scene_toolbar_max_{0.0f, 0.0f};
    bool play_mode_active_ = false;
    bool play_mode_paused_ = false;
    float editor_grid_base_size_ = 1.0f;
    EditorSelection selection_;
    nexus::editor::EditorCommandStack command_stack_;
    nexus::editor::EditorTransaction inspector_transform_transaction_;
    nexus::editor::EditorTransaction inspector_name_transaction_;
    nexus::editor::EditorTransaction gizmo_transform_transaction_;
    GameObjectId inspector_transform_object_id_;
    Transform inspector_transform_before_;
    nexus::editor::TransformCommandOperation inspector_transform_operation_ =
        nexus::editor::TransformCommandOperation::Position;
    bool inspector_transform_changed_ = false;
    GameObjectId inspector_name_object_id_;
    std::string inspector_name_before_;
    bool inspector_name_changed_ = false;
    GameObjectId gizmo_transform_object_id_;
    Transform gizmo_transform_before_;
    nexus::editor::TransformCommandOperation gizmo_transform_operation_ =
        nexus::editor::TransformCommandOperation::Position;
    bool gizmo_transform_changed_ = false;
    GameObjectId renaming_game_object_id_;
    std::array<char, 128> hierarchy_rename_buffer_{};
    std::array<char, 128> hierarchy_search_buffer_{};
    HierarchyComponentFilter hierarchy_component_filter_ =
        HierarchyComponentFilter::All;
    bool hierarchy_filter_active_ = false;
    std::unordered_set<GameObjectId> hierarchy_visible_objects_;
    std::unordered_set<GameObjectId> hierarchy_direct_matches_;
    std::unordered_map<GameObjectId, std::unordered_set<uint32_t>>
        hierarchy_visible_model_nodes_;
    GameObjectId hierarchy_duplicate_request_;
    GameObjectId hierarchy_delete_request_;
    GameObjectId hierarchy_reparent_child_request_;
    GameObjectId hierarchy_reparent_parent_request_;
    bool dock_layout_initialized_ = false;
    std::optional<std::filesystem::path> pending_model_drop_;
    nexus::editor::EditorSceneDocumentState scene_document_;
    std::array<char, 128> new_scene_name_buffer_{"New Scene"};
    bool new_scene_popup_requested_ = false;
    bool unsaved_scene_popup_requested_ = false;
    PendingSceneAction pending_scene_action_ = PendingSceneAction::None;
    std::filesystem::path pending_scene_path_;
    bool close_confirmed_ = false;
    bool asset_load_active_ = false;
    float asset_load_progress_ = 0.0f;
    std::string asset_load_label_;
};
