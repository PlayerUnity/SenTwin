#pragma once

#include "EditorConsole.h"
#include "EditorProjectPanel.h"
#include "InputActionsEditorModel.h"
#include "../runtime/ui/UIVisibilityDiagnostics.h"
#include "BuildSettingsWindowModel.h"
#include "BuildSettingsBuildController.h"
#include "../assets/input/InputActionAssetLoadService.h"
#include "ScriptInspectorModel.h"
#include "EditorSelection.h"
#include "EditorCommandStack.h"
#include "EditorTransaction.h"
#include "SceneRevisionState.h"
#include "EditorPlayModeController.h"
#include "EditorPlaySessionSnapshot.h"
#include "PlayEnterPreflight.h"
#include "SceneLoadRequestState.h"
#include "TransformCommand.h"
#include "GameObjectPropertyCommands.h"
#include "ComponentPropertyCommand.h"
#include "AddComponentCommand.h"
#include "RemoveComponentCommand.h"
#include "InspectorComponentMenu.h"
#include "EditorPicker.h"
#include "SetMaterialReferenceCommand.h"
#include "SetMeshReferenceCommand.h"
#include "SetModelReferenceCommand.h"
#include "AssetReferenceDropRouting.h"
#include "CreateGameObjectCommand.h"
#include "DeleteGameObjectCommand.h"
#include "DuplicateGameObjectCommand.h"
#include "InstantiatePrefabCommand.h"
#include "PrefabInstanceCommand.h"
#include "ReparentGameObjectCommand.h"
#include "HierarchyObjectDrag.h"
#include "HierarchyCreatePolicy.h"
#include "HierarchyPrefabSavePolicy.h"
#include "EditorBackgroundTasksPanel.h"
#include "preview/ModelPreviewProvider.h"
#include "preview/AssetPreviewApplicationSession.h"
#include "preview/InspectorAssetPreviewPolicy.h"
#include "../PrimitiveMeshFactory.h"
#include "../assets/core/AssetBounds.h"
#include "../core/EditorRuntimeContext.h"
#include "../core/ProjectContext.h"
#include "../scene/SceneRestoreTransaction.h"
#include "../runtime/RuntimeBehaviorRegistry.h"
#include "../runtime/RuntimeBehaviorWorld.h"
#include "../physics/PhysicsRuntimeSession.h"
#include "../physics/PhysicsSceneBridge.h"
#include "../input/InputRouter.h"
#include "../input/PlatformInputBackend.h"
#include "../runtime/ui/RuntimeUIPointerEventSystem.h"
#include "../runtime/ui/RuntimeUIKeyboardEventSystem.h"
#include "../runtime/ui/UIRuntimeLayoutSystem.h"

#include <glm/glm.hpp>
#include <imgui.h>
#include <ImGuizmo.h>
#include <array>
#include <future>
#include <optional>
#include <atomic>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <deque>
#include <vector>

class Scene;
class ModelInstance;
class GameObject;
class TransformComponent;
class ModelComponent;
class MeshRendererComponent;
class CameraComponent;
class DirectionalLightComponent;
class ColliderComponent;
class RigidbodyComponent;
class UIRectComponent;
class UICanvasComponent;
class UIImageComponent;
class UITextComponent;
class UIButtonComponent;

#include "EditorSceneDocumentState.h"
#include "EditorSceneSession.h"
#include "UIEditorPanelState.h"
#include "UIEditorPreviewFonts.h"
#include "UIEditorViewport.h"

namespace nexus::editor { class EditorProjectLifecycle; }

class EditorLayer :
    private nexus::editor::ITransformCommandTargetResolver,
    private nexus::editor::IGameObjectPropertyCommandTargetResolver,
    private nexus::editor::IComponentPropertyCommandTargetResolver,
    private nexus::editor::IAddComponentCommandTargetResolver,
    private nexus::editor::IRemoveComponentCommandTargetResolver,
    private nexus::editor::ISetMaterialReferenceCommandTargetResolver,
    private nexus::editor::ISetMeshReferenceCommandTargetResolver,
    private nexus::editor::ISetModelReferenceCommandTargetResolver,
    private nexus::editor::ICreateGameObjectCommandTargetResolver,
    private nexus::editor::IDeleteGameObjectCommandTargetResolver,
    private nexus::editor::IDuplicateGameObjectCommandTargetResolver,
    private nexus::editor::IInstantiatePrefabCommandTargetResolver,
    private nexus::editor::IPrefabInstanceCommandResolver,
    private nexus::editor::IReparentGameObjectCommandTargetResolver,
    private nexus::runtime::IRuntimeMutation,
    private nexus::runtime::IRuntimeInputProvider {
public:
    EditorLayer();
    void set_contexts(
        const nexus::core::EditorRuntimeContext& editor_context,
        const nexus::core::ProjectContext& project_context,
        nexus::editor::EditorProjectLifecycle* project_lifecycle = nullptr);
    void set_scene(
        Scene* scene,
        const std::filesystem::path& current_scene_path = {});
    void set_scene_texture(ImTextureID texture_id);
    void set_game_texture(ImTextureID texture_id);
    void set_view_texture_sizes(ImVec2 scene_size, ImVec2 game_size) {
        scene_texture_size_ = scene_size;
        game_texture_size_ = game_size;
    }
    ImVec2 scene_viewport_requested_size() const { return scene_viewport_requested_size_; }
    ImVec2 game_viewport_requested_size() const { return game_viewport_requested_size_; }
    void set_input_backend(nexus::input::IPlatformInputBackend* backend) noexcept;
    void set_scene_camera_matrices(const glm::mat4& view, const glm::mat4& projection);
    void set_scene_camera_speed(float speed) { scene_camera_speed_ = speed; }
    void draw();
    bool update_play_runtime(float delta_time);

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
    bool ui_diagnostics_enabled() const { return ui_diagnostics_enabled_; }
    void set_ui_diagnostics(nexus::runtime::ui::UiVisibilityDiagnostics value) { ui_diagnostics_ = value; }
    bool is_scene_viewport_hovered() const { return routed_input_.scene_camera_allowed; }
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
    void queue_project_external_drop(std::vector<std::filesystem::path> paths, float x, float y) {
        project_panel_.queue_external_file_drop(std::move(paths),x,y);
    }
    const GameObjectId& selected_game_object_id() const {
        return selection_.primary_id();
    }
    uint32_t selected_model_node_index() const {
        return selection_.model_node() ? selection_.model_node()->node_index : UINT32_MAX;
    }
    std::optional<nexus::scene::SceneRestoreNotification>
        take_scene_restore_notification();
    void set_asset_load_progress(
        bool active, float progress, std::string label);
    void set_runtime_background_tasks(
        std::vector<nexus::editor::EditorTaskViewModel> tasks);
    void set_status_metrics(nexus::editor::EditorStatusMetrics metrics);
    void set_asset_preview_bridge(
        EditorProjectPanel::AssetPreviewQuery query,
        EditorProjectPanel::AssetPreviewTextureResolver texture_resolver,
        std::uint64_t project_lifecycle_operation_token);
    void set_asset_preview_gpu_consumer(
        nexus::editor::preview::AssetPreviewApplicationSession::GpuConsumer consumer) {
        asset_preview_gpu_consumer_ = std::move(consumer);
    }
    nexus::editor::preview::AssetPreviewApplicationSession& asset_preview_session() { return asset_preview_session_; }
    bool request_close();
    bool take_close_confirmed();
    void begin_project_close();
    void restore_editor_session(
        const nexus::editor::EditorSessionState& state);
    void capture_editor_session(
        nexus::editor::EditorSessionState& state) const;

private:
    float scene_camera_speed_ = 2.5f;
    double scene_speed_hud_until_ = 0;
    bool capture_runtime_input(
        nexus::runtime::InputActionSnapshot& output) override;
    void refresh_input_routing();
    void invalidate_runtime_input(nexus::input::RuntimeInputInvalidationReason reason);
    void request_runtime_input_asset_load(const std::string& asset_uuid);
    void select_project_runtime_input_asset();
    void pump_runtime_input_asset_loads();
    void use_empty_runtime_input_asset(std::string_view reason);
    void draw_main_menu_bar();
    void process_scene_shortcuts();
    void draw_dockspace();
    void setup_default_dock_layout(unsigned int dockspace_id);
    void draw_toolbar();
    bool enter_play_mode();
    bool begin_stop_play_mode();
    void process_deferred_play_restore();
    void restore_play_selection(
        const nexus::editor::EditorPlaySelectionSnapshot& snapshot);
    nexus::editor::PlayEnterPreflightInput play_enter_preflight_input() const;
    bool finish_edits_for_play_enter();
    nexus::editor::EditorPlaySessionSnapshot capture_play_session_snapshot(
        nexus::scene::SceneAuthoringSnapshot authoring_scene) const;
    void draw_viewport();
    void draw_scene_transform_toolbar();
    std::optional<Aabb> selected_scene_bounds() const;
    std::optional<Aabb> active_scene_bounds() const;
    void draw_game_view();
    void draw_ui_editor();
    void cancel_ui_editor_drag();
    void draw_hierarchy();
    void draw_game_object_node(GameObject& object);
    struct HierarchyFlatRow {
        GameObjectId object_id;
        uint32_t model_node_index = 0;
        int depth = 0;
        bool model_node = false;
    };
    void append_hierarchy_object_rows(
        const GameObjectId& id, int depth,
        std::vector<HierarchyFlatRow>& rows);
    void append_hierarchy_model_rows(
        const GameObjectId& object_id, const ModelInstance& instance,
        uint32_t node_index, int depth,
        std::vector<HierarchyFlatRow>& rows);
    void draw_flat_model_node(const HierarchyFlatRow& row);
    void rebuild_hierarchy_filter();
    bool hierarchy_object_visible(const GameObjectId& id) const;
    void draw_inspector();
    void synchronize_asset_preview_session();
    void bind_asset_preview_session();
    bool draw_asset_inspector_preview(
        const std::filesystem::path& asset_path);
    void hide_inspector_asset_preview();
    void draw_game_object_header(GameObject& object);
    bool draw_component_header(
        GameObject& object,
        ComponentType component_type,
        const char* label,
        bool default_open = true);
    void draw_add_component_popup(GameObject& object);
    std::string inspector_picker_scope(const GameObject& object) const;
    void open_asset_picker(nexus::editor::EditorPickerState& picker, const char* popup,
        const GameObject& object, nexus::assets::AssetType type,
        const std::string& current, bool allow_none = false);
    void reset_inspector_pickers();
    void refresh_script_inspector_manifest();
    void attach_script_type(GameObject& object, const nexus::editor::ScriptInspectorType& type,
        const std::string& asset_uuid, bool replace = false);
    void attach_script_from_path(GameObject& object, const std::filesystem::path& path, bool replace = false);
    void accept_script_drop(GameObject& object, bool replace = false);
    void submit_inspector_component_commands(GameObject& object);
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
    void draw_collider_component(GameObject& object,
        ColliderComponent& component);
    void draw_rigidbody_component(GameObject& object,
        RigidbodyComponent& component);
    void draw_ui_rect_component(GameObject& object,
        UIRectComponent& component);
    void draw_ui_canvas_component(GameObject& object,
        UICanvasComponent& component);
    void draw_ui_image_component(GameObject& object,
        UIImageComponent& component);
    void draw_ui_text_component(GameObject& object,
        UITextComponent& component);
    void draw_ui_button_component(GameObject& object,
        UIButtonComponent& component);
    void draw_script_component(
        GameObject& object,
        nexus::scene::ScriptComponent& component,
        bool read_only);
    void execute_script_snapshot_command(
        GameObject& object,
        std::string property_id,
        const nexus::scene::ScriptSnapshot& before,
        const nexus::scene::ScriptSnapshot& after);
    void process_script_property_item(
        GameObject& object,
        std::string_view property_id,
        const nexus::scene::ScriptSnapshot& before_frame,
        const nexus::scene::ScriptSnapshot& candidate,
        bool value_changed);
    void draw_missing_asset_warning(
        const char* asset_type,
        const std::string& uuid,
        const char* fallback);
    void draw_physics_debug_overlay();
    void draw_transform_gizmo();
    void commit_gizmo_edit_transaction();
    void process_inspector_transform_item(
        GameObject& object,
        const Transform& before_frame,
        const Transform& candidate,
        nexus::editor::TransformCommandOperation operation,
        bool value_changed);
    void process_component_property_item(
        GameObject& object,
        ComponentType component_type,
        nexus::scene::ComponentPropertyId property_id,
        const nexus::scene::ComponentPropertyValue& before_frame,
        const nexus::scene::ComponentPropertyValue& candidate,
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
    nexus::editor::EditorCommandScope current_command_scope() const;
    void begin_new_scene_generation(
        const std::filesystem::path& scene_path,
        bool preserve_document_identity);
    nexus::editor::EditorCommandContext command_context();
    void reset_command_scope();
    void cancel_active_component_property_transaction();
    bool finish_active_edit_session_before_begin(
        nexus::editor::EditorCommandContext& context);
    void reconcile_active_edit_session();
    void trace_editor_command_merge(
        const std::string& command_name,
        const std::string& merge_key) const override;
    void report_editor_command_result(
        const char* operation,
        const nexus::editor::EditorCommandResult& result) const override;
    void trace_editor_command_result_policy(
        const char* operation,
        const nexus::editor::EditorCommandResult& result,
        std::size_t undo_count,
        std::size_t redo_count,
        std::size_t snapshot_bytes,
        bool dangerous_operations_blocked) const override;
    void trace_editor_edit_session(const char* event) const override;
    uint64_t current_scene_revision_state_id() const override;
    uint64_t record_scene_command_mutation() override;
    bool supports_scene_revision() const override { return true; }
    bool restore_scene_command_state(uint64_t state_id) override;
    void begin_editor_edit_preview() override;
    void commit_editor_edit_preview() override;
    void cancel_editor_edit_preview() override;
    nexus::editor::EditorCommandResult apply_transform(
        const GameObjectId& game_object_id,
        const Transform& transform) override;
    nexus::runtime::RuntimeBehaviorResult apply(
        const nexus::runtime::RuntimeMutationRequest& request) override;
    std::optional<Transform> read_local_transform(
        const GameObjectId& object_id) const override;
    nexus::editor::EditorCommandResult rename_game_object(
        const GameObjectId& game_object_id,
        const std::string& name) override;
    nexus::editor::EditorCommandResult set_game_object_active(
        const GameObjectId& game_object_id,
        bool active) override;
    nexus::editor::EditorCommandResult set_game_object_layer(
        const GameObjectId& game_object_id,
        std::uint8_t layer) override;
    nexus::editor::EditorCommandResult validate_component_property(
        const GameObjectId& object_id,
        ComponentType component_type,
        nexus::scene::ComponentPropertyId property_id,
        const nexus::scene::ComponentPropertyValue& value) const override;
    nexus::editor::EditorCommandResult write_component_property(
        const GameObjectId& object_id,
        ComponentType component_type,
        nexus::scene::ComponentPropertyId property_id,
        const nexus::scene::ComponentPropertyValue& value) override;
    nexus::editor::EditorCommandResult validate_script_component_snapshot(
        const GameObjectId& object_id,
        const nexus::scene::ScriptSnapshot& snapshot) const override;
    nexus::editor::EditorCommandResult write_script_component_snapshot(
        const GameObjectId& object_id,
        const nexus::scene::ScriptSnapshot& snapshot) override;
    nexus::editor::EditorCommandResult add_component_for_command(
        const GameObjectId& object_id,
        ComponentType component_type,
        nexus::scene::ComponentSnapshot& created_snapshot) override;
    nexus::editor::EditorCommandResult capture_component_for_command(
        const GameObjectId& object_id,
        ComponentType component_type,
        nexus::scene::ComponentSnapshot& snapshot) const override;
    nexus::editor::EditorCommandResult remove_component_for_command(
        const GameObjectId& object_id,
        ComponentType component_type) override;
    nexus::editor::EditorCommandResult restore_component_for_command(
        const GameObjectId& object_id,
        const nexus::scene::ComponentSnapshot& snapshot) override;
    nexus::editor::EditorCommandResult validate_material_reference(
        const GameObjectId& object_id,
        const nexus::scene::AssetReferenceSlot& slot,
        const nexus::scene::AssetReferenceValue& value) const override;
    nexus::editor::EditorCommandResult write_material_reference(
        const GameObjectId& object_id,
        const nexus::scene::AssetReferenceSlot& slot,
        const nexus::scene::AssetReferenceValue& value) override;
    nexus::editor::EditorCommandResult validate_mesh_reference(
        const GameObjectId& object_id,
        const nexus::scene::AssetReferenceSlot& slot,
        const nexus::scene::AssetReferenceValue& value) const override;
    nexus::editor::EditorCommandResult write_mesh_reference(
        const GameObjectId& object_id,
        const nexus::scene::AssetReferenceSlot& slot,
        const nexus::scene::AssetReferenceValue& value) override;
    nexus::editor::EditorCommandResult validate_model_reference(
        const GameObjectId& object_id,
        const nexus::scene::AssetReferenceSlot& slot,
        const nexus::scene::AssetReferenceValue& value) const override;
    nexus::editor::EditorCommandResult switch_model_reference(
        const GameObjectId& object_id,
        const nexus::scene::AssetReferenceSlot& slot,
        const nexus::scene::AssetReferenceValue& value,
        std::uint64_t* request_generation) override;
    nexus::editor::EditorCommandResult restore_game_object(
        const GameObjectSnapshot& snapshot) override;
    nexus::editor::EditorCommandResult remove_created_game_object(
        const GameObjectId& game_object_id,
        GameObjectSnapshot& removed_snapshot) override;
    bool game_object_exists(
        const GameObjectId& game_object_id) const override;
    void select_game_object_after_command(
        const GameObjectId& game_object_id) override;
    std::optional<nexus::scene::GameObjectSubtreeSnapshot>
        capture_delete_subtree(
            const GameObjectId& root_id,
            std::string* error) const override;
    nexus::editor::EditorCommandResult delete_scene_subtree(
        const GameObjectId& root_id) override;
    nexus::editor::EditorCommandResult restore_delete_subtree(
        const nexus::scene::GameObjectSubtreeSnapshot& snapshot,
        const GameObjectId& parent_id,
        std::size_t sibling_index) override;
    bool scene_game_object_exists(const GameObjectId& id) const override;
    nexus::editor::DeleteGameObjectSelectionSnapshot
        capture_delete_selection() const override;
    void apply_delete_selection(
        const nexus::editor::DeleteGameObjectSelectionSnapshot& selection,
        bool restore) override;
    void mark_delete_scene_modified() override;
    void trace_delete_command(
        const char* phase,
        const GameObjectId& target_id,
        std::size_t snapshot_bytes,
        std::size_t subtree_objects,
        double elapsed_milliseconds) const override;
    std::optional<nexus::scene::GameObjectSubtreeSnapshot>
        capture_duplicate_source(
            const GameObjectId& source_id,
            std::string* error) const override;
    std::optional<nexus::scene::ClonedGameObjectSubtreeSnapshot>
        clone_duplicate_source(
            const nexus::scene::GameObjectSubtreeSnapshot& source,
            std::string* error) const override;
    nexus::editor::EditorCommandResult restore_duplicate_subtree(
        const nexus::scene::GameObjectSubtreeSnapshot& snapshot,
        const GameObjectId& parent_id,
        std::size_t sibling_index) override;
    nexus::editor::EditorCommandResult delete_duplicate_subtree(
        const GameObjectId& duplicate_root_id) override;
    bool duplicate_game_object_exists(
        const GameObjectId& id) const override;
    nexus::editor::DuplicateGameObjectSelectionSnapshot
        capture_duplicate_selection() const override;
    void apply_duplicate_selection(
        const nexus::editor::DuplicateGameObjectSelectionSnapshot&
            previous_selection,
        const GameObjectId& duplicate_root_id,
        bool restore_previous) override;
    void mark_duplicate_scene_modified() override;
    void trace_duplicate_command(
        const char* phase,
        const GameObjectId& duplicate_root_id,
        std::size_t snapshot_bytes,
        std::size_t subtree_objects,
        std::size_t resource_references,
        double elapsed_milliseconds) const override;
    nexus::editor::EditorCommandResult restore_prefab_instance(
        const nexus::scene::PreparedPrefabInstance& instance) override;
    nexus::editor::EditorCommandResult remove_prefab_instance(
        const GameObjectId& root_id) override;
    bool prefab_game_object_exists(const GameObjectId& id) const override;
    void select_prefab_instance(const GameObjectId& root_id) override;
    nexus::editor::EditorCommandResult apply_prefab_instance_state(
        const nexus::scene::GameObjectSubtreeSnapshot& snapshot,
        const nexus::scene::PrefabInstanceIdentity& identity,
        std::shared_ptr<const nexus::scene::PrefabData> baseline,
        std::uint64_t generation, bool unpacked) override;
    std::optional<nexus::scene::GameObjectHierarchyLocation>
        query_reparent_location(const GameObjectId& id) const override;
    std::optional<nexus::editor::ReparentGameObjectTransformState>
        query_reparent_transform(const GameObjectId& id) const override;
    std::optional<nexus::scene::GameObjectReparentPlan>
        can_reparent_game_object(
            const nexus::scene::GameObjectReparentRequest& request) override;
    nexus::editor::EditorCommandResult reparent_game_object_for_command(
        const nexus::scene::GameObjectReparentRequest& request) override;
    nexus::editor::EditorCommandResult restore_reparent_state_for_command(
        const GameObjectId& id,
        const nexus::scene::GameObjectHierarchyLocation& location,
        const std::optional<Transform>& local_transform) override;
    void trace_reparent_command(
        const char* phase,
        const GameObjectId& object_id,
        const nexus::scene::GameObjectHierarchyLocation& before,
        const nexus::scene::GameObjectHierarchyLocation& after,
        bool keep_world_transform,
        double elapsed_milliseconds) const override;
    void submit_hierarchy_reparent(
        const nexus::scene::GameObjectReparentRequest& request);
    void select_scene_object_at(const ImVec2& mouse_position);
    void draw_view_gizmo();
    void draw_project();
    void draw_console();
    void draw_project_diagnostics();
    void draw_input_actions_editor();
    void draw_build_settings();
    void pump_player_build();
    bool start_player_build(bool run_after_build);
    bool launch_built_player(const std::filesystem::path& output_directory);
    void request_close_input_actions_editor();
    void open_project_directory(const std::filesystem::path& path) const;
    std::vector<nexus::editor::EditorTaskViewModel> background_tasks() const;
    void open_trace_log_directory() const;
    bool assign_material_to_object(
        const GameObjectId& object_id,
        const std::filesystem::path& path);
    bool assign_model_to_object(
        const GameObjectId& object_id,
        const std::filesystem::path& path);
    void accept_model_instance_drop(const ImGuiPayload& payload,
        const nexus::editor::ModelDropLocation& location,
        std::optional<glm::vec3> world_position = std::nullopt);
    std::optional<glm::vec3> model_drop_scene_position(const ImVec2& mouse) const;
    void commit_model_instance_drop();
    bool instantiate_prefab_from_path(
        const std::filesystem::path& path,
        const GameObjectId& parent_id = {});
    void sync_selected_material_to_scene();
    void draw_hierarchy_create_menu(
        const nexus::editor::HierarchyCreateTarget& target,
        bool child_menu);
    void save_hierarchy_object_as_prefab(
        const nexus::editor::HierarchyPrefabSaveRequest& request);
    bool create_prefab_from_game_object(
        const nexus::editor::HierarchyPrefabSaveRequest& request,
        const std::filesystem::path& target,
        std::string* error = nullptr);
    void create_hierarchy_game_object(
        GameObjectSnapshotKind kind,
        const nexus::editor::HierarchyCreateTarget& target,
        std::optional<PrimitiveMeshType> primitive_type = std::nullopt);
    void create_game_object_from_snapshot(GameObjectSnapshot snapshot);
    bool copy_selected_game_objects();
    void paste_game_objects_from_clipboard(std::optional<GameObjectId> parent = std::nullopt);
    void duplicate_selected_object();
    void duplicate_object_with_command(const GameObjectId& source_id);
    void delete_selected_object();
    void draw_new_scene_dialog();
    void draw_unsaved_scene_dialog();
    void request_scene_action_open(
        const std::filesystem::path& path);
    void continue_pending_scene_action();
    uint64_t scene_state_fingerprint() const;
    void mark_scene_saved();
    void record_external_scene_mutation(const char* reason);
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
    void pump_scene_load_request();
    bool scene_commands_allowed() const;
    bool authoring_edits_allowed() const;
    void synchronize_project_lifecycle();
    GameObject* selected_game_object();
    const GameObject* selected_game_object() const;
    MeshRendererComponent* selected_mesh_renderer();
    const MeshRendererComponent* selected_mesh_renderer() const;
    ModelInstance* selected_model_instance();
    const ModelInstance* selected_model_instance() const;
    void select_game_object(const GameObjectId& id);
    void start_hierarchy_object_drag(const GameObject& object);
    void accept_hierarchy_object_drop(const ImGuiPayload& payload,const GameObjectId& target,
        nexus::editor::HierarchyReparentDropZone zone,ImVec2 min,ImVec2 max);
    void reveal_hierarchy_selection();
    bool hierarchy_selection_can_delete() const;
    void request_hierarchy_delete_selection();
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
    ImVec2 scene_texture_size_{};
    ImVec2 game_texture_size_{};
    ImVec2 scene_viewport_requested_size_{};
    ImVec2 game_viewport_requested_size_{};
    EditorConsole console_;
    nexus::editor::EditorBackgroundTasksPanel background_tasks_panel_;
    std::vector<nexus::editor::EditorTaskViewModel> runtime_background_tasks_;
    nexus::editor::EditorTaskHistory task_history_;
    nexus::editor::EditorStatusMetrics status_metrics_;
    bool background_tasks_open_ = false;
    bool project_diagnostics_open_ = false;
    bool input_actions_editor_open_ = false;
    bool build_settings_open_ = false;
    nexus::editor::BuildSettingsWindowModel build_settings_model_;
    nexus::editor::BuildSettingsBuildController player_build_;
    std::array<char, 1024> player_build_output_path_{};
    bool input_actions_editor_focused_ = false;
    bool input_actions_close_requested_ = false;
    bool input_actions_close_for_editor_ = false;
    std::optional<std::filesystem::path> pending_input_actions_asset_open_;
    nexus::editor::InputActionsEditorModel input_actions_editor_;
    std::size_t input_actions_selected_map_ = 0;
    std::size_t input_actions_selected_action_ = 0;
    std::size_t input_actions_selected_binding_ = 0;
    std::array<char, 128> input_actions_search_{};
    std::string input_actions_editor_error_;
    std::string project_diagnostics_status_;
    EditorProjectPanel project_panel_;
    nexus::editor::preview::AssetPreviewApplicationSession asset_preview_session_;
    nexus::editor::preview::AssetPreviewApplicationSession::GpuConsumer
        asset_preview_gpu_consumer_;
    EditorProjectPanel::AssetPreviewTextureResolver asset_preview_texture_resolver_;
    bool asset_preview_project_closing_ = false;
    nexus::editor::preview::InspectorPreviewBinding inspector_preview_binding_;
    std::filesystem::path inspector_preview_asset_path_;
    std::uint64_t inspector_preview_selection_generation_ = 1;
    std::uint64_t inspector_preview_settings_generation_ = nexus::editor::preview::InspectorPreviewSettingsGeneration;
    float inspector_model_preview_yaw_ = 25.0f;
    float inspector_model_preview_pitch_ = -15.0f;
    float inspector_model_preview_zoom_ = 1.0f;
    bool inspector_model_preview_dragging_ = false;
    bool inspector_normal_map_readable_ = false;
    glm::mat4 scene_view_matrix_{1.0f};
    glm::mat4 scene_projection_matrix_{1.0f};
    ImGuizmo::OPERATION gizmo_operation_ = ImGuizmo::TRANSLATE;
    ImGuizmo::MODE gizmo_mode_ = ImGuizmo::LOCAL;
    ImGuizmo::OPERATION active_gizmo_axis_ = ImGuizmo::ROTATE_X;
    bool has_active_gizmo_axis_ = false;
    ImVec2 scene_viewport_min_{0.0f, 0.0f};
    ImVec2 scene_viewport_size_{0.0f, 0.0f};
    ImVec2 game_viewport_size_{0.0f, 0.0f};
    ImVec2 game_viewport_min_{0.0f, 0.0f};
    bool scene_view_visible_ = false;
    bool game_view_visible_ = false;
    bool ui_diagnostics_enabled_ = false;
    nexus::runtime::ui::UiVisibilityDiagnostics ui_diagnostics_;
    nexus::runtime::RuntimeInputSnapshot game_view_input_;
    nexus::input::IPlatformInputBackend* input_backend_ = nullptr;
    nexus::input::InputRouter input_router_;
    nexus::input::InputActionRuntime runtime_input_actions_;
    nexus::runtime::ui::UIRuntimeLayoutSystem input_ui_layout_;
    nexus::runtime::ui::RuntimeUIPointerEventSystem ui_pointer_events_;
    nexus::runtime::ui::RuntimeUIKeyboardEventSystem ui_keyboard_events_;
    std::vector<nexus::runtime::ui::UIPointerEvent> pending_ui_pointer_events_;
    bool ui_left_button_suppressed_until_release_ = false;
    std::vector<nexus::runtime::ui::UiButtonPresentation> ui_button_presentation_;
    std::unordered_map<GameObjectId, std::uint64_t> ui_button_click_counts_;
    std::uint64_t runtime_input_action_asset_generation_ = 1;
    std::shared_ptr<nexus::assets::InputActionAssetLoadService>
        runtime_input_asset_loader_;
    struct PendingRuntimeInputAssetLoad {
        std::shared_ptr<nexus::assets::InputActionAssetLoadService> loader;
        std::future<nexus::assets::InputActionAssetLoadResult> future;
    };
    std::vector<PendingRuntimeInputAssetLoad> pending_runtime_input_asset_loads_;
    std::string runtime_input_asset_uuid_;
    std::filesystem::path runtime_input_asset_path_;
    bool runtime_input_missing_warning_emitted_ = false;
    double input_route_milliseconds_ = 0.0;
    double input_action_resolve_milliseconds_ = 0.0;
    std::size_t input_snapshot_bytes_ = 0;
    std::uint64_t input_trace_frame_ = 0;
    std::uint64_t dropped_expired_input_snapshots_ = 0;
    nexus::input::RoutedInputFrame routed_input_;
    bool scene_viewport_hovered_ = false;
    bool scene_viewport_focused_ = false;
    bool scene_camera_captured_ = false;
    bool game_view_focused_ = false;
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
    nexus::editor::EditorPlayModeController play_mode_controller_;
    nexus::runtime::RuntimeBehaviorRegistry runtime_behavior_registry_;
    std::unique_ptr<nexus::runtime::RuntimeBehaviorWorld>
        runtime_behavior_world_;
    std::unique_ptr<nexus::physics::PhysicsRuntimeSession> physics_runtime_session_;
    std::unique_ptr<nexus::physics::PhysicsSceneBridge> physics_scene_bridge_;
    nexus::runtime::RuntimeFixedStepClock runtime_fixed_clock_;
    double physics_dropped_trace_seconds_ = 0.0;
    std::uint32_t physics_drop_trace_frames_ = 0;
    bool physics_debug_draw_enabled_ = false;
    bool physics_debug_contacts_enabled_ = false;
    bool physics_debug_raycast_enabled_ = true;
    std::vector<nexus::physics::PhysicsContactEvent> physics_debug_contacts_;
    std::uint64_t physics_dropped_substeps_ = 0;
    std::uint64_t physics_contact_event_count_ = 0;
    double physics_step_milliseconds_ = 0.0;
    bool runtime_step_requested_ = false;
    nexus::editor::PlayIdentityModel play_identities_;
    std::optional<nexus::editor::EditorPlaySessionSnapshot>
        play_session_snapshot_;
    std::optional<nexus::scene::SceneRestoreNotification>
        pending_scene_restore_notification_;
    float editor_grid_base_size_ = 1.0f;
    EditorSelection selection_;
    nexus::editor::EditorCommandStack command_stack_;
    mutable std::unordered_map<
        std::string, nexus::editor::EditorCommandClock::time_point>
        command_console_report_times_;
    uint64_t command_history_trace_frame_ = 0;
    uint64_t command_history_traced_generation_ = 0;
    nexus::editor::EditorEditSession edit_session_;
    // Transitional UI aliases intentionally reference one state machine. They
    // cannot be active independently or apply different transaction rules.
    nexus::editor::EditorEditSession& inspector_transform_transaction_ =
        edit_session_;
    nexus::editor::EditorEditSession& inspector_name_transaction_ =
        edit_session_;
    nexus::editor::EditorEditSession&
        inspector_component_property_transaction_ = edit_session_;
    nexus::editor::EditorEditSession& gizmo_transform_transaction_ =
        edit_session_;
    GameObjectId inspector_transform_object_id_;
    Transform inspector_transform_before_;
    nexus::editor::TransformCommandOperation inspector_transform_operation_ =
        nexus::editor::TransformCommandOperation::Position;
    bool inspector_transform_changed_ = false;
    GameObjectId inspector_name_object_id_;
    std::string inspector_name_before_;
    std::array<char, 128> inspector_name_buffer_{};
    GameObjectId inspector_name_buffer_object_id_;
    bool inspector_name_changed_ = false;
    GameObjectId inspector_component_property_object_id_;
    ComponentType inspector_component_property_component_type_ =
        ComponentType::Unknown;
    nexus::scene::ComponentPropertyId inspector_component_property_id_ =
        nexus::scene::ComponentPropertyId::CameraFieldOfViewDegrees;
    nexus::scene::ComponentPropertyValue inspector_component_property_before_ =
        false;
    bool inspector_component_property_changed_ = false;
    std::string inspector_script_property_id_;
    nexus::scene::ScriptSnapshot inspector_script_property_before_;
    nexus::editor::ScriptInspectorManifest script_inspector_manifest_;
    std::uint64_t script_inspector_manifest_generation_ = 0;
    std::string script_inspector_project_uuid_;
    std::uint64_t script_inspector_project_generation_ = 0;
    std::filesystem::path script_inspector_manifest_path_;
    std::string script_inspector_manifest_error_;
    std::string script_play_block_reason_;
    std::optional<ComponentType> inspector_remove_component_request_;
    bool inspector_add_component_popup_open_ = false;
    GameObjectId inspector_add_component_object_id_;
    std::array<char, 96> inspector_component_search_{};
    nexus::editor::EditorPickerState component_picker_, model_picker_, material_picker_,
        texture_picker_, font_picker_, script_picker_;
    bool edit_session_preview_active_ = false;
    bool edit_session_modified_before_ = false;
    std::string command_scene_identity_;
    uint64_t command_scene_generation_ = 0;
    nexus::editor::SceneLoadRequestState scene_load_requests_;
    struct PendingSceneLoadValidation {
        uint64_t generation = 0;
        std::filesystem::path path;
        std::string project_uuid;
        uint64_t project_operation_token = 0;
        std::atomic<bool> ready{false};
        bool valid = false;
        std::mutex mutex;
        std::string error;
    };
    std::shared_ptr<PendingSceneLoadValidation> pending_scene_load_;
    nexus::editor::EditorProjectLifecycle* project_lifecycle_ = nullptr;
    GameObjectId gizmo_transform_object_id_;
    Transform gizmo_transform_before_;
    nexus::editor::TransformCommandOperation gizmo_transform_operation_ =
        nexus::editor::TransformCommandOperation::Position;
    bool gizmo_transform_changed_ = false;
    bool gizmo_was_using_ = false;
    bool gizmo_cancelled_until_release_ = false;
    glm::mat4 gizmo_world_before_{1.0f};
    GameObjectId renaming_game_object_id_;
    std::array<char, 128> hierarchy_rename_buffer_{};
    bool hierarchy_rename_focus_requested_ = false;
    bool hierarchy_rename_activated_ = false;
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
    std::optional<nexus::editor::HierarchyPrefabSaveRequest>
        hierarchy_save_prefab_request_;
    std::unordered_map<std::string,
        nexus::editor::HierarchyPrefabSaveRequest>
        pending_prefab_source_links_;
    std::vector<GameObjectId> hierarchy_multi_delete_requests_;
    std::vector<nexus::scene::GameObjectSubtreeSnapshot>
        hierarchy_clipboard_snapshots_;
    nexus::editor::EditorCommandScope hierarchy_clipboard_scope_;
    bool hierarchy_paste_requested_ = false;
    std::optional<GameObjectId> hierarchy_paste_parent_;
    GameObjectId hierarchy_reveal_id_;
    std::optional<uint32_t> hierarchy_reveal_node_;
    GameObjectId hierarchy_last_focus_id_;
    bool hierarchy_close_focus_ = false;
    GameObjectId hierarchy_selection_anchor_;
    GameObjectId hierarchy_pending_selection_id_;
    bool hierarchy_pending_ctrl_ = false;
    bool hierarchy_pending_shift_ = false;
    std::vector<GameObjectId> hierarchy_drawn_ids_;
    nexus::editor::HierarchyCreateTarget hierarchy_context_target_;
    bool hierarchy_row_right_clicked_ = false;
    bool hierarchy_right_click_available_ = false;
    bool hierarchy_context_source_node_ = false;
    nexus::editor::EditorSessionState::HierarchyObservation hierarchy_observation_;
    nexus::editor::EditorSessionState::HierarchyObservation hierarchy_close_observation_;
    bool hierarchy_session_closing_ = false;
    std::optional<float> hierarchy_restore_scroll_;
    std::unordered_map<GameObjectId,std::unordered_set<std::string>> hierarchy_restore_nodes_;
    std::optional<nexus::scene::GameObjectReparentRequest>
        hierarchy_reparent_request_;
    std::unordered_set<GameObjectId> hierarchy_force_open_ids_;
    std::unordered_set<GameObjectId> hierarchy_expanded_ids_;
    std::unordered_map<GameObjectId, std::unordered_set<uint32_t>>
        hierarchy_expanded_model_nodes_;
    bool hierarchy_flat_mode_ = false;
    int hierarchy_flat_depth_ = 0;
    uint64_t hierarchy_drag_scene_generation_ = 0;
    std::string hierarchy_drag_payload_;
    nexus::editor::HierarchyDragAssist hierarchy_drag_assist_;
    std::optional<nexus::editor::HierarchyBatchDrop> hierarchy_object_drop_;
    bool hierarchy_drag_cancelled_ = false;
    bool hierarchy_drag_hovered_ = false;
    std::vector<double> hierarchy_cpu_samples_;
    double hierarchy_stats_time_ = 0;
    uint64_t hierarchy_stats_rows_ = 0, hierarchy_stats_drawn_ = 0;
    uint64_t hierarchy_stats_rebuilds_ = 0, hierarchy_stats_search_rebuilds_ = 0;
    bool dock_layout_initialized_ = false;
    nexus::editor::UIEditorPanelState ui_editor_panel_;
    nexus::editor::UIEditorCanvasWorkspace ui_editor_workspace_;
    std::vector<GameObjectId> ui_editor_canvas_ids_;
    std::string ui_editor_canvas_scope_;
    std::uint64_t ui_editor_canvas_list_generation_ = 0;
    std::vector<nexus::editor::EditorSessionState::CanvasPlacement> ui_editor_pending_positions_;
    std::filesystem::path ui_editor_pending_scene_;
    std::string ui_editor_pending_project_;
    GameObjectId ui_editor_canvas_drag_;
    nexus::runtime::ui::UiVec2 ui_editor_canvas_drag_mouse_{}, ui_editor_canvas_drag_before_{};
    std::map<GameObjectId,nexus::editor::UIEditorPreview> ui_editor_canvas_previews_;
    std::map<GameObjectId,std::pair<std::uint64_t,std::uint64_t>> ui_editor_preview_versions_;
    nexus::runtime::ui::UiLayoutSceneSnapshot ui_editor_layout_snapshot_;
    std::vector<nexus::runtime::ui::UiSolidRectVisual> ui_editor_image_visuals_;
    std::vector<nexus::runtime::ui::UiTextVisual> ui_editor_text_visuals_;
    std::uint64_t ui_editor_source_generation_ = 0;
    nexus::editor::UIEditorPreviewFonts::Paths ui_editor_font_paths_;
    std::string ui_editor_font_stamp_;
    double ui_editor_font_poll_time_ = 0;
    std::optional<nexus::editor::UIEditorCreationTarget> ui_editor_creation_popup_target_;
    nexus::editor::UIEditorPreview ui_editor_preview_;
    nexus::editor::UIEditorPreviewFonts ui_editor_fonts_;
    std::uint64_t ui_editor_font_generation_ = 0;
    nexus::editor::UIEditorViewport ui_editor_viewport_;
    GameObjectId ui_editor_viewport_canvas_;
    int ui_editor_pan_button_ = -1;
    GameObjectId ui_editor_drag_object_;
    nexus::editor::UIEditorRectDrag ui_editor_rect_drag_;
    nexus::editor::UIEditorSnapSettings ui_editor_snap_settings_;
    nexus::runtime::ui::UiCalculatedRect ui_editor_drag_parent_{};
    nexus::runtime::ui::UiRectData ui_editor_drag_before_rect_{};
    std::vector<nexus::runtime::ui::UiCalculatedRect> ui_editor_alignment_rects_;
    GameObjectId ui_editor_nudge_object_;
    nexus::editor::UIEditorRectResize ui_editor_rect_resize_;
    int ui_editor_resize_handle_ = -1;
    ImVec2 ui_editor_drag_workspace_origin_{}, ui_editor_drag_workspace_size_{};
    nexus::runtime::ui::UiVec2 ui_editor_drag_view_origin_{}, ui_editor_drag_resolution_{};
    float ui_editor_drag_zoom_ = 1;
    bool ui_editor_navigation_visible_ = false;
    bool ui_editor_navigation_focused_ = false;
    ImVec2 ui_editor_navigation_min_{}, ui_editor_navigation_max_{};
    std::optional<std::filesystem::path> pending_model_drop_;
    struct PendingModelAssetDrop {
        nexus::editor::ModelAssetDrag asset;
        nexus::editor::EditorCommandScope scope;
        nexus::editor::ModelDropLocation location;
        std::optional<glm::vec3> world_position;
    };
    std::optional<PendingModelAssetDrop> pending_model_asset_drop_;
    nexus::editor::EditorSceneDocumentState scene_document_;
    nexus::editor::SceneRevisionState scene_revision_;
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
