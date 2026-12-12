#pragma once
#include "SetViewDisplayCommand.h"

#include "EditorConsole.h"
#include "../core/FrameDiagnosticsExport.h"
#include "../runtime/ui/RuntimeUIInputFieldSystem.h"
#include "EditorProjectPanel.h"
#include "InputActionsEditorModel.h"
#include "../runtime/ui/UIVisibilityDiagnostics.h"
#include "BuildSettingsWindowModel.h"
#include "BuildSettingsBuildController.h"
#include "ScriptInspectorController.h"
#include "EditorSelection.h"
#include "EditorCommandStack.h"
#include "PrefabApplyCommand.h"
#include "ModelAnimationCommand.h"
#include "ConvertLegacyModelCommand.h"
#include "EditorTransaction.h"
#include "SceneRevisionState.h"
#include "EditorPlayModeController.h"
#include "EditorPlaySessionSnapshot.h"
#include "SceneLoadRequestState.h"
#include "TransformCommand.h"
#include "GameObjectPropertyCommands.h"
#include "ComponentPropertyCommand.h"
#include "AddComponentCommand.h"
#include "RemoveComponentCommand.h"
#include "SetMaterialReferenceCommand.h"
#include "SetMeshReferenceCommand.h"
#include "SetModelReferenceCommand.h"
#include "CreateGameObjectCommand.h"
#include "DeleteGameObjectCommand.h"
#include "DuplicateGameObjectCommand.h"
#include "InstantiatePrefabCommand.h"
#include "PrefabInstanceCommand.h"
#include "ReparentGameObjectCommand.h"
#include "HierarchyPrefabSavePolicy.h"
#include "HierarchyController.h"
#include "HierarchyPanel.h"
#include "SceneViewPresentation.h"
#include "ProfilerPanel.h"
#include "InspectorPanel.h"
#include "EditorBackgroundTasksPanel.h"
#include "EditorTaskViewModel.h"
#include "ProjectDiagnosticsPanel.h"
#include "preview/AssetPreviewApplicationSession.h"
#include "../assets/core/AssetBounds.h"
#include "../core/EditorRuntimeContext.h"
#include "../core/ProjectContext.h"
#include "../scene/SceneRestoreNotification.h"
#include "../runtime/RuntimeBehaviorRegistry.h"
#include "../runtime/RuntimeFixedStepClock.h"
#include "../physics/PhysicsContactEvent.h"
#include "../input/InputRouter.h"
#include "../input/InputActionRuntime.h"
#include "../scene/ComponentSnapshot.h"
#include "../scene/ComponentProperty.h"
#include "../scene/Transform.h"
#include "../scene/GameObjectId.h"
#include "../runtime/ui/UIDrawCommand.h"
#include "../runtime/ui/UITextLayout.h"
#include "../runtime/ui/RuntimeUiTypes.h"
#include "../runtime/ui/RuntimeUIPointerEventSystem.h"
#include "../runtime/ui/RuntimeUIKeyboardEventSystem.h"
#include "../runtime/ui/UIRuntimeLayoutSystem.h"
#include "../runtime/ui/SceneUIInteractionCache.h"

#include <glm/glm.hpp>
#include <imgui.h>
#include <ImGuizmo.h>
#include <array>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include <memory>
#include <filesystem>
#include <map>
#include <string_view>
#include <cstdint>

class Scene;
class ModelInstance;
class GameObject;
class TransformComponent;
class ModelComponent;
class MeshRendererComponent;
class CameraComponent;
class DirectionalLightComponent;
struct RenderProxySelectionId;

#include "EditorSceneDocumentState.h"
#include "EditorSceneSession.h"
#include "UIEditorPanelState.h"
#include "UIEditorPreviewFonts.h"
#include "UIEditorPreview.h"
#include "UIEditorViewport.h"

namespace sentwin::editor { class EditorProjectLifecycle; }
namespace sentwin::editor { struct PlayEnterPreflightInput; }
namespace sentwin::editor { enum class PlaybackToolbarAction; }
namespace sentwin::input { class IPlatformInputBackend; }
namespace sentwin::assets { class InputActionAssetLoadService; }
namespace sentwin::runtime { class RuntimeBehaviorWorld; }
namespace sentwin::physics { class PhysicsRuntimeSession; class PhysicsSceneBridge; }

namespace sentwin::tests { class ResourceMaintenanceAcceptance; }
class EditorLayer :
    private sentwin::editor::IViewDisplayCommandResolver,
    private sentwin::editor::ITransformCommandTargetResolver,
    private sentwin::editor::IGameObjectPropertyCommandTargetResolver,
    private sentwin::editor::IComponentPropertyCommandTargetResolver,
    private sentwin::editor::IAddComponentCommandTargetResolver,
    private sentwin::editor::IRemoveComponentCommandTargetResolver,
    private sentwin::editor::IInspectorComponentBatchResolver,
    private sentwin::editor::IPrefabApplyCommandResolver,
    private sentwin::editor::IModelAnimationCommandResolver,
    private sentwin::editor::ILegacyModelConversionResolver,
    private sentwin::editor::ISetMaterialReferenceCommandTargetResolver,
    private sentwin::editor::ISetMeshReferenceCommandTargetResolver,
    private sentwin::editor::ISetModelReferenceCommandTargetResolver,
    private sentwin::editor::ICreateGameObjectCommandTargetResolver,
    private sentwin::editor::IDeleteGameObjectCommandTargetResolver,
    private sentwin::editor::IDuplicateGameObjectCommandTargetResolver,
    private sentwin::editor::IInstantiatePrefabCommandTargetResolver,
    private sentwin::editor::IPrefabInstanceCommandResolver,
    private sentwin::editor::IReparentGameObjectCommandTargetResolver,
    private sentwin::runtime::IRuntimeMutation,
    private sentwin::runtime::IRuntimeInputProvider {
public:
    friend class sentwin::tests::ResourceMaintenanceAcceptance;
    EditorLayer();
    ~EditorLayer();
    void set_contexts(
        const sentwin::core::EditorRuntimeContext& editor_context,
        const sentwin::core::ProjectContext& project_context,
        sentwin::editor::EditorProjectLifecycle* project_lifecycle = nullptr);
    void set_scene(
        Scene* scene,
        const std::filesystem::path& current_scene_path = {});
    void set_scene_texture(ImTextureID texture_id, ImVec2 extent);
    void set_game_texture(ImTextureID texture_id, ImVec2 extent);
    void set_game_query_output(ImVec2 extent, bool ready) { game_query_extent_=extent; game_query_ready_=ready; }
    ImVec2 scene_viewport_requested_size() const { return scene_viewport_requested_size_; }
    ImVec2 game_viewport_requested_size() const { return game_viewport_requested_size_; }
    void set_input_backend(sentwin::input::IPlatformInputBackend* backend) noexcept;
    void set_scene_camera_matrices(const glm::mat4& view, const glm::mat4& projection);
    void set_scene_camera_speed(float speed) { scene_camera_speed_ = speed; }
    void draw();
    // true: Play owns/suppresses this Scene frame, even on failure. false:
    // Edit Mode may run the ordinary Scene update; not a Tick success flag.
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
    void set_ui_diagnostics(sentwin::runtime::ui::UiVisibilityDiagnostics value) { ui_diagnostics_ = value; }
    bool is_scene_viewport_hovered() const { return routed_input_.scene_camera_allowed; }
    bool is_scene_camera_input_blocked() const { return scene_camera_input_blocked_; }
    bool is_scene_hand_tool_active() const { return scene_hand_tool_active_; }
    bool hi_z_occlusion_enabled() const { return hi_z_occlusion_enabled_; }
    float scene_viewport_mouse_wheel_delta() const { return scene_viewport_mouse_wheel_delta_; }
    std::optional<sentwin::editor::scene_view::FocusTarget> scene_focus_target() const;
    bool editor_grid_visible() const { return editor_grid_visible_; }
    bool scene_lighting_enabled() const { return scene_lighting_enabled_; }
    float editor_grid_base_size() const { return editor_grid_base_size_; }
    std::optional<float> scene_exposure_override() const {
        return scene_exposure_override_enabled_ ? std::optional<float>{scene_exposure_override_ev_} : std::nullopt;
    }
    std::optional<std::filesystem::path> take_pending_model_drop();
    void queue_project_external_drop(std::vector<std::filesystem::path> paths, float x, float y);
    const GameObjectId& selected_game_object_id() const {
        return selection_.primary_id();
    }
    uint32_t selected_model_node_index() const {
        return selection_.model_node() ? selection_.model_node()->node_index : UINT32_MAX;
    }
    std::optional<sentwin::scene::SceneRestoreNotification>
        take_scene_restore_notification();
    void set_runtime_background_tasks(
        std::vector<sentwin::editor::EditorTaskViewModel> tasks);
    void set_status_metrics(sentwin::editor::EditorStatusMetrics metrics);
    void tick_profiler(const std::filesystem::path& logs,const sentwin::editor::ProfilerSession::Resources& resources){
        profiler_panel_.session.tick(sentwin::core::diagnostics::monotonic_nanoseconds(),logs,resources);
    }
    void set_environment_status(uint64_t scope,uint64_t lifetime,const std::string& uuid,const char* state,const std::string& reason,bool previous) {
        environment_status_scope_=scope;environment_status_lifetime_=lifetime;environment_previous_=previous;
        if(environment_status_uuid_!=uuid)environment_status_uuid_=uuid;
        if(environment_state_!=state)environment_state_=state;
        if(environment_error_!=reason)environment_error_=reason;
    }
    void set_spot_shadow_query(sentwin::scene::SpotShadowInspectorQuery query) {spot_shadow_query_=std::move(query);}
    void set_point_shadow_query(sentwin::scene::PointShadowInspectorQuery query) {point_shadow_query_=std::move(query);}
    std::optional<std::pair<uint64_t,std::string>> take_environment_retry(){return std::exchange(environment_retry_,{});}
    void set_asset_preview_bridge(
        EditorProjectPanel::AssetPreviewQuery query,
        EditorProjectPanel::AssetPreviewTextureResolver texture_resolver,
        std::uint64_t project_lifecycle_operation_token);
    void set_asset_preview_gpu_consumer(
        sentwin::editor::preview::AssetPreviewApplicationSession::GpuConsumer consumer);
    sentwin::editor::preview::AssetPreviewApplicationSession& asset_preview_session() { return asset_preview_session_; }
    bool request_close();
    bool take_close_confirmed();
    void begin_project_close();
    void restore_editor_session(
        const sentwin::editor::EditorSessionState& state);
    void capture_editor_session(
        sentwin::editor::EditorSessionState& state) const;

private:
    float scene_camera_speed_ = 2.5f;
    double scene_speed_hud_until_ = 0;
    bool capture_runtime_input(
        sentwin::runtime::InputActionSnapshot& output) override;
    void refresh_input_routing();
    void invalidate_runtime_input(sentwin::input::RuntimeInputInvalidationReason reason);
    void request_runtime_input_asset_load(const std::string& asset_uuid);
    void select_project_runtime_input_asset();
    void pump_runtime_input_asset_loads();
    void use_empty_runtime_input_asset(std::string_view reason);
    sentwin::editor::PlaybackToolbarAction draw_main_menu_bar();
    void process_scene_shortcuts();
    void draw_dockspace();
    void setup_default_dock_layout(unsigned int dockspace_id);
    void handle_playback_toolbar_action(sentwin::editor::PlaybackToolbarAction action);
    bool enter_play_mode();
    bool begin_stop_play_mode();
    void process_deferred_play_restore();
    void restore_play_selection(
        const sentwin::editor::EditorPlaySelectionSnapshot& snapshot);
    sentwin::editor::PlayEnterPreflightInput play_enter_preflight_input() const;
    bool finish_edits_for_play_enter();
    sentwin::editor::EditorPlaySessionSnapshot capture_play_session_snapshot(
        sentwin::scene::SceneAuthoringSnapshot authoring_scene) const;
    void draw_viewport();
    void draw_scene_transform_toolbar();
    std::optional<Aabb> selected_scene_bounds() const;
    std::optional<Aabb> active_scene_bounds() const;
    void draw_game_view();
    void draw_ui_editor();
    void cancel_ui_editor_drag();
    void draw_hierarchy();
    void draw_inspector();
    void synchronize_asset_preview_session();
    void bind_asset_preview_session();
    void draw_physics_debug_overlay();
    void draw_transform_gizmo();
    void undo_editor_command();
    void redo_editor_command();
    std::string command_scene_id() const;
    sentwin::editor::EditorCommandScope current_command_scope() const;
    void begin_new_scene_generation(
        const std::filesystem::path& scene_path,
        bool preserve_document_identity);
    sentwin::editor::EditorCommandContext command_context();
    void reset_command_scope();
    void cancel_active_component_property_transaction();
    bool finish_active_edit_session_before_begin(
        sentwin::editor::EditorCommandContext& context);
    void reconcile_active_edit_session();
    void trace_editor_command_merge(
        const std::string& command_name,
        const std::string& merge_key) const override;
    void report_editor_command_result(
        const char* operation,
        const sentwin::editor::EditorCommandResult& result) const override;
    void trace_editor_command_result_policy(
        const char* operation,
        const sentwin::editor::EditorCommandResult& result,
        std::size_t undo_count,
        std::size_t redo_count,
        std::size_t snapshot_bytes,
        bool dangerous_operations_blocked) const override;
    void trace_editor_edit_session(const char* event) const override;
    uint64_t current_scene_revision_state_id() const override;
    uint64_t record_scene_command_mutation() override;
    bool supports_scene_revision() const override { return true; }
    std::optional<sentwin::editor::SceneRevisionState::Snapshot> capture_scene_revision_checkpoint() const override;
    void restore_scene_revision_checkpoint(const sentwin::editor::SceneRevisionState::Snapshot&) noexcept override;
    bool restore_scene_command_state(uint64_t state_id) override;
    void begin_editor_edit_preview() override;
    void commit_editor_edit_preview() override;
    void cancel_editor_edit_preview() override;
    sentwin::editor::EditorCommandResult apply_transform(
        const GameObjectId& game_object_id,
        const Transform& transform) override;
    sentwin::runtime::RuntimeBehaviorResult apply(
        const sentwin::runtime::RuntimeMutationRequest& request) override;
    std::optional<Transform> read_local_transform(
        const GameObjectId& object_id) const override;
    std::optional<sentwin::runtime::ui::RuntimeTextRead> read_input_field(const GameObjectId&,std::uint64_t) const override;
    std::optional<sentwin::runtime::RuntimeLocalLightState> read_local_light(const sentwin::runtime::RuntimeLocalLightIdentity&) const override;
    sentwin::editor::EditorCommandResult rename_game_object(
        const GameObjectId& game_object_id,
        const std::string& name) override;
    sentwin::editor::EditorCommandResult set_game_object_active(
        const GameObjectId& game_object_id,
        bool active) override;
    sentwin::editor::EditorCommandResult set_game_object_layer(
        const GameObjectId& game_object_id,
        std::uint8_t layer) override;
    sentwin::editor::EditorCommandResult validate_component_property(
        const GameObjectId& object_id,
        ComponentType component_type,
        sentwin::scene::ComponentPropertyId property_id,
        const sentwin::scene::ComponentPropertyValue& value) const override;
    sentwin::editor::EditorCommandResult write_component_property(
        const GameObjectId& object_id,
        ComponentType component_type,
        sentwin::scene::ComponentPropertyId property_id,
        const sentwin::scene::ComponentPropertyValue& value) override;
    sentwin::editor::EditorCommandResult write_component_property_exact(
        const GameObjectId& object_id, ComponentType component_type,
        sentwin::scene::ComponentPropertyId property_id,
        const sentwin::scene::ComponentPropertyValue& value) override;
    sentwin::editor::EditorCommandResult write_component_property(
        const GameObjectId& object_id, ComponentType component_type,
        sentwin::scene::ComponentPropertyId property_id,
        const sentwin::scene::ComponentPropertyValue& value, float equality_tolerance);
    sentwin::editor::EditorCommandResult validate_script_component_snapshot(
        const GameObjectId& object_id,
        const sentwin::scene::ScriptSnapshot& snapshot) const override;
    sentwin::editor::EditorCommandResult write_script_component_snapshot(
        const GameObjectId& object_id,
        const sentwin::scene::ScriptSnapshot& snapshot) override;
    sentwin::editor::EditorCommandResult add_component_for_command(
        const GameObjectId& object_id,
        ComponentType component_type,
        sentwin::scene::ComponentSnapshot& created_snapshot) override;
    sentwin::editor::EditorCommandResult capture_component_for_command(
        const GameObjectId& object_id,
        ComponentType component_type,
        sentwin::scene::ComponentSnapshot& snapshot) const override;
    sentwin::editor::EditorCommandResult remove_component_for_command(
        const GameObjectId& object_id,
        ComponentType component_type) override;
    sentwin::editor::EditorCommandResult restore_component_for_command(
        const GameObjectId& object_id,
        const sentwin::scene::ComponentSnapshot& snapshot) override;
    Scene* scene_for_component_batch() override;
    Scene* prefab_apply_scene() override;
    Scene* model_animation_scene() override;
    Scene* legacy_model_conversion_scene() override;
    bool legacy_model_conversion_selected(const GameObjectId&) const override;
    EditorSelection prepare_legacy_model_owner_selection(const GameObjectId&) const override;
    void publish_legacy_model_owner_selection(EditorSelection&&) noexcept override;
    sentwin::editor::EditorCommandResult validate_material_reference(
        const GameObjectId& object_id,
        const sentwin::scene::AssetReferenceSlot& slot,
        const sentwin::scene::AssetReferenceValue& value) const override;
    sentwin::editor::EditorCommandResult write_material_reference(
        const GameObjectId& object_id,
        const sentwin::scene::AssetReferenceSlot& slot,
        const sentwin::scene::AssetReferenceValue& value) override;
    sentwin::editor::EditorCommandResult validate_mesh_reference(
        const GameObjectId& object_id,
        const sentwin::scene::AssetReferenceSlot& slot,
        const sentwin::scene::AssetReferenceValue& value) const override;
    sentwin::editor::EditorCommandResult write_mesh_reference(
        const GameObjectId& object_id,
        const sentwin::scene::AssetReferenceSlot& slot,
        const sentwin::scene::AssetReferenceValue& value) override;
    sentwin::editor::EditorCommandResult validate_model_reference(
        const GameObjectId& object_id,
        const sentwin::scene::AssetReferenceSlot& slot,
        const sentwin::scene::AssetReferenceValue& value) const override;
    sentwin::editor::EditorCommandResult switch_model_reference(
        const GameObjectId& object_id,
        const sentwin::scene::AssetReferenceSlot& slot,
        const sentwin::scene::AssetReferenceValue& value,
        std::uint64_t* request_generation) override;
    sentwin::editor::EditorCommandResult restore_game_object(
        const GameObjectSnapshot& snapshot) override;
    sentwin::editor::EditorCommandResult remove_created_game_object(
        const GameObjectId& game_object_id,
        GameObjectSnapshot& removed_snapshot) override;
    bool game_object_exists(
        const GameObjectId& game_object_id) const override;
    void select_game_object_after_command(
        const GameObjectId& game_object_id) override;
    std::optional<sentwin::scene::GameObjectSubtreeSnapshot>
        capture_delete_subtree(
            const GameObjectId& root_id,
            std::string* error) const override;
    sentwin::editor::EditorCommandResult delete_scene_subtree(
        const GameObjectId& root_id) override;
    sentwin::editor::EditorCommandResult restore_delete_subtree(
        const sentwin::scene::GameObjectSubtreeSnapshot& snapshot,
        const GameObjectId& parent_id,
        std::size_t sibling_index) override;
    bool scene_game_object_exists(const GameObjectId& id) const override;
    sentwin::editor::DeleteGameObjectSelectionSnapshot
        capture_delete_selection() const override;
    void apply_delete_selection(
        const sentwin::editor::DeleteGameObjectSelectionSnapshot& selection,
        bool restore) override;
    void mark_delete_scene_modified() override;
    void trace_delete_command(
        const char* phase,
        const GameObjectId& target_id,
        std::size_t snapshot_bytes,
        std::size_t subtree_objects,
        double elapsed_milliseconds) const override;
    std::optional<sentwin::scene::GameObjectSubtreeSnapshot>
        capture_duplicate_source(
            const GameObjectId& source_id,
            std::string* error) const override;
    std::optional<sentwin::scene::ClonedGameObjectSubtreeSnapshot>
        clone_duplicate_source(
            const sentwin::scene::GameObjectSubtreeSnapshot& source,
            std::string* error) const override;
    sentwin::editor::EditorCommandResult restore_duplicate_subtree(
        const sentwin::scene::GameObjectSubtreeSnapshot& snapshot,
        const GameObjectId& parent_id,
        std::size_t sibling_index) override;
    sentwin::editor::EditorCommandResult delete_duplicate_subtree(
        const GameObjectId& duplicate_root_id) override;
    bool duplicate_game_object_exists(
        const GameObjectId& id) const override;
    sentwin::editor::DuplicateGameObjectSelectionSnapshot
        capture_duplicate_selection() const override;
    void apply_duplicate_selection(
        const sentwin::editor::DuplicateGameObjectSelectionSnapshot&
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
    sentwin::editor::EditorCommandResult restore_prefab_instance(
        const sentwin::scene::PreparedPrefabInstance& instance) override;
    sentwin::editor::EditorCommandResult remove_prefab_instance(
        const GameObjectId& root_id) override;
    bool prefab_game_object_exists(const GameObjectId& id) const override;
    void select_prefab_instance(const GameObjectId& root_id) override;
    sentwin::editor::EditorCommandResult apply_prefab_instance_state(
        const sentwin::scene::GameObjectSubtreeSnapshot& snapshot,
        const sentwin::scene::PrefabInstanceIdentity& identity,
        std::shared_ptr<const sentwin::scene::PrefabData> baseline,
        std::uint64_t generation, bool unpacked) override;
    std::optional<sentwin::scene::GameObjectHierarchyLocation>
        query_reparent_location(const GameObjectId& id) const override;
    std::optional<sentwin::editor::ReparentGameObjectTransformState>
        query_reparent_transform(const GameObjectId& id) const override;
    std::optional<sentwin::scene::GameObjectReparentPlan>
        can_reparent_game_object(
            const sentwin::scene::GameObjectReparentRequest& request) override;
    sentwin::editor::EditorCommandResult reparent_game_object_for_command(
        const sentwin::scene::GameObjectReparentRequest& request) override;
    sentwin::editor::EditorCommandResult restore_reparent_state_for_command(
        const GameObjectId& id,
        const sentwin::scene::GameObjectHierarchyLocation& location,
        const std::optional<Transform>& local_transform) override;
    void trace_reparent_command(
        const char* phase,
        const GameObjectId& object_id,
        const sentwin::scene::GameObjectHierarchyLocation& before,
        const sentwin::scene::GameObjectHierarchyLocation& after,
        bool keep_world_transform,
        double elapsed_milliseconds) const override;
    void select_scene_object_at(const ImVec2& mouse_position);
    RenderProxySelectionId scene_object_at(const ImVec2& mouse_position) const;
    void draw_view_gizmo();
    void draw_project();
    void sync_published_model_prefabs(bool force);
    uint64_t model_prefab_sync_scene_ = 0;
    uint64_t model_prefab_sync_registry_ = 0;
    bool model_prefab_sync_requested_ = false;
    void draw_console();
    void draw_project_diagnostics();
    void draw_input_actions_editor();
    void draw_build_settings();
    void pump_player_build();
    bool start_player_build(bool run_after_build);
    bool launch_built_player(const std::filesystem::path& output_directory);
    void request_close_input_actions_editor();
    void open_project_directory(const std::filesystem::path& path) const;
    std::vector<sentwin::editor::EditorTaskViewModel> background_tasks() const;
    void open_trace_log_directory() const;
    bool assign_material_to_object(
        const GameObjectId& object_id,
        const std::filesystem::path& path);
    bool assign_model_to_object(
        const GameObjectId& object_id,
        const std::filesystem::path& path);
    void accept_model_instance_drop(const ImGuiPayload& payload,
        const sentwin::editor::ModelDropLocation& location,
        std::optional<glm::vec3> world_position = std::nullopt);
    std::optional<glm::vec3> model_drop_scene_position(const ImVec2& mouse) const;
    void commit_model_instance_drop();
    void save_hierarchy_object_as_prefab(
        const sentwin::editor::HierarchyPrefabSaveRequest& request);
    bool create_prefab_from_game_object(
        const sentwin::editor::HierarchyPrefabSaveRequest& request,
        const std::filesystem::path& target,
        std::string* error = nullptr);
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
    void validate_selection();

private:
    enum class PendingSceneAction : uint8_t {
        None,
        New,
        Open,
        Close,
    };
    Scene* scene_ = nullptr;
    sentwin::core::EditorRuntimeContext editor_context_{};
    sentwin::core::ProjectContext project_context_{};
    ImTextureID scene_texture_id_ = ImTextureID_Invalid;
    ImTextureID game_texture_id_ = ImTextureID_Invalid;
    ImVec2 scene_texture_size_{};
    ImVec2 game_texture_size_{};
    ImVec2 scene_viewport_requested_size_{};
    ImVec2 game_viewport_requested_size_{};
    EditorConsole console_;
    sentwin::editor::EditorBackgroundTasksPanel background_tasks_panel_;
    std::vector<sentwin::editor::EditorTaskViewModel> runtime_background_tasks_;
    sentwin::editor::EditorTaskHistory task_history_;
    sentwin::editor::EditorStatusMetrics status_metrics_;
    bool background_tasks_open_ = false;
    sentwin::editor::ProjectDiagnosticsPanel project_diagnostics_panel_;
    bool input_actions_editor_open_ = false;
    bool build_settings_open_ = false;
    sentwin::editor::BuildSettingsWindowModel build_settings_model_;
    sentwin::editor::BuildSettingsBuildController player_build_;
    std::array<char, 1024> player_build_output_path_{};
    bool input_actions_editor_focused_ = false;
    bool input_actions_close_requested_ = false;
    bool input_actions_close_for_editor_ = false;
    std::optional<std::filesystem::path> pending_input_actions_asset_open_;
    sentwin::editor::InputActionsEditorModel input_actions_editor_;
    std::size_t input_actions_selected_map_ = 0;
    std::size_t input_actions_selected_action_ = 0;
    std::size_t input_actions_selected_binding_ = 0;
    std::array<char, 128> input_actions_search_{};
    std::string input_actions_editor_error_;
    std::string project_diagnostics_status_;
    EditorProjectPanel project_panel_;
    sentwin::editor::preview::AssetPreviewApplicationSession asset_preview_session_;
    sentwin::editor::preview::AssetPreviewApplicationSession::GpuConsumer
        asset_preview_gpu_consumer_;
    EditorProjectPanel::AssetPreviewTextureResolver asset_preview_texture_resolver_;
    bool asset_preview_project_closing_ = false;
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
    bool coordinate_diagnostics_enabled_ = false;
    ImVec2 game_image_extent_{0,0}; // Extent paired with the last actual Image, not a resize request.
    ImVec2 game_query_extent_{0,0};
    bool game_query_ready_ = false;
    sentwin::runtime::ui::UiVisibilityDiagnostics ui_diagnostics_;
    sentwin::runtime::RuntimeInputSnapshot game_view_input_;
    sentwin::input::IPlatformInputBackend* input_backend_ = nullptr;
    sentwin::input::InputRouter input_router_;
    sentwin::input::InputActionRuntime runtime_input_actions_;
    sentwin::runtime::ui::SceneUIInteractionCache ui_interaction_cache_;
    sentwin::runtime::ui::RuntimeUIPointerEventSystem ui_pointer_events_;
    sentwin::runtime::ui::RuntimeUIKeyboardEventSystem ui_keyboard_events_;
    sentwin::runtime::ui::RuntimeUIInputFieldSystem ui_input_fields_;
    std::vector<sentwin::runtime::ui::UIPointerEvent> pending_ui_pointer_events_;
    bool ui_left_button_suppressed_until_release_ = false;
    std::vector<sentwin::runtime::ui::UiButtonPresentation> ui_button_presentation_;
    std::unordered_map<GameObjectId, std::uint64_t> ui_button_click_counts_;
    std::uint64_t runtime_input_action_asset_generation_ = 1;
    std::shared_ptr<sentwin::assets::InputActionAssetLoadService>
        runtime_input_asset_loader_;
    struct PendingRuntimeInputAssetLoad;
    std::vector<PendingRuntimeInputAssetLoad> pending_runtime_input_asset_loads_;
    std::string runtime_input_asset_uuid_;
    std::filesystem::path runtime_input_asset_path_;
    bool runtime_input_missing_warning_emitted_ = false;
    double input_route_milliseconds_ = 0.0;
    double input_action_resolve_milliseconds_ = 0.0;
    std::size_t input_snapshot_bytes_ = 0;
    std::uint64_t input_trace_frame_ = 0;
    std::uint64_t dropped_expired_input_snapshots_ = 0;
    sentwin::input::RoutedInputFrame routed_input_;
    bool scene_viewport_hovered_ = false;
    bool scene_viewport_focused_ = false;
    bool scene_camera_captured_ = false;
    bool game_view_focused_ = false;
    bool scene_camera_input_blocked_ = false;
    bool scene_hand_tool_active_ = false;
    bool hi_z_occlusion_enabled_ = true;
    float scene_viewport_mouse_wheel_delta_ = 0.0f;
    std::optional<sentwin::editor::scene_view::FocusDistance> scene_focus_distance_;
    bool scene_frame_all_requested_ = false;
    bool editor_grid_visible_ = true;
    bool scene_lighting_enabled_ = true;
    bool editor_snap_enabled_ = false;
    float editor_move_snap_ = 1.0f;
    float editor_rotate_snap_degrees_ = 15.0f;
    float editor_scale_snap_ = 0.1f;
    ImVec2 scene_toolbar_min_{0.0f, 0.0f};
    ImVec2 scene_toolbar_max_{0.0f, 0.0f};
    bool play_mode_active_ = false;
    bool play_mode_paused_ = false;
    sentwin::editor::EditorPlayModeController play_mode_controller_;
    sentwin::runtime::RuntimeBehaviorRegistry runtime_behavior_registry_;
    std::unique_ptr<sentwin::runtime::RuntimeBehaviorWorld>
        runtime_behavior_world_;
    std::unique_ptr<sentwin::physics::PhysicsRuntimeSession> physics_runtime_session_;
    std::unique_ptr<sentwin::physics::PhysicsSceneBridge> physics_scene_bridge_;
    sentwin::runtime::RuntimeFixedStepClock runtime_fixed_clock_;
    double physics_dropped_trace_seconds_ = 0.0;
    std::uint32_t physics_drop_trace_frames_ = 0;
    bool physics_debug_draw_enabled_ = false;
    bool physics_debug_contacts_enabled_ = false;
    bool physics_debug_raycast_enabled_ = true;
    std::vector<sentwin::physics::PhysicsContactEvent> physics_debug_contacts_;
    std::uint64_t physics_dropped_substeps_ = 0;
    std::uint64_t physics_contact_event_count_ = 0;
    double physics_step_milliseconds_ = 0.0;
    bool runtime_step_requested_ = false;
    sentwin::editor::PlayIdentityModel play_identities_;
    std::optional<sentwin::editor::EditorPlaySessionSnapshot>
        play_session_snapshot_;
    std::optional<sentwin::scene::SceneRestoreNotification>
        pending_scene_restore_notification_;
    float editor_grid_base_size_ = 1.0f;
    bool scene_exposure_override_enabled_ = false;
    float scene_exposure_override_ev_ = 0.0f;
    ImGuiID scene_display_popup_id_ = 0;
    std::string environment_status_uuid_,environment_state_,environment_error_;
    uint64_t environment_status_scope_=0,environment_status_lifetime_=0;
    bool environment_previous_=false;
    sentwin::scene::SpotShadowInspectorQuery spot_shadow_query_;
    sentwin::scene::PointShadowInspectorQuery point_shadow_query_;
    std::optional<std::pair<uint64_t,std::string>> environment_retry_;
    sentwin::editor::EditorCommandResult write_view_display(const sentwin::scene::ViewDisplaySettings&) override;
    EditorSelection selection_;
    sentwin::editor::EditorCommandStack command_stack_;
    mutable std::unordered_map<
        std::string, sentwin::editor::EditorCommandClock::time_point>
        command_console_report_times_;
    uint64_t command_history_trace_frame_ = 0;
    uint64_t command_history_traced_generation_ = 0;
    sentwin::editor::EditorEditSession edit_session_;
    sentwin::editor::ScriptInspectorController script_inspector_;
    std::string script_play_block_reason_;
    sentwin::editor::InspectorPanel inspector_panel_;
    bool edit_session_preview_active_ = false;
    bool edit_session_modified_before_ = false;
    std::string command_scene_identity_;
    uint64_t command_scene_generation_ = 0;
    sentwin::editor::SceneLoadRequestState scene_load_requests_;
    struct PendingSceneLoadValidation;
    std::shared_ptr<PendingSceneLoadValidation> pending_scene_load_;
    sentwin::editor::EditorProjectLifecycle* project_lifecycle_ = nullptr;
    bool gizmo_was_using_ = false;
    bool gizmo_cancelled_until_release_ = false;
    sentwin::editor::HierarchyController hierarchy_controller_;
    sentwin::editor::HierarchyPanel hierarchy_panel_;
    std::unordered_map<std::string, sentwin::editor::HierarchyPrefabSaveRequest> pending_prefab_source_links_;
    bool dock_layout_initialized_ = false;
    sentwin::editor::ProfilerPanel profiler_panel_;
    sentwin::editor::UIEditorPanelState ui_editor_panel_;
    sentwin::editor::UIEditorCanvasWorkspace ui_editor_workspace_;
    std::vector<GameObjectId> ui_editor_canvas_ids_;
    std::string ui_editor_canvas_scope_;
    std::uint64_t ui_editor_canvas_list_generation_ = 0;
    std::vector<sentwin::editor::EditorSessionState::CanvasPlacement> ui_editor_pending_positions_;
    std::filesystem::path ui_editor_pending_scene_;
    std::string ui_editor_pending_project_;
    GameObjectId ui_editor_canvas_drag_;
    sentwin::runtime::ui::UiVec2 ui_editor_canvas_drag_mouse_{}, ui_editor_canvas_drag_before_{};
    std::map<GameObjectId,sentwin::editor::UIEditorPreview> ui_editor_canvas_previews_;
    std::map<GameObjectId,std::pair<std::uint64_t,std::uint64_t>> ui_editor_preview_versions_;
    sentwin::runtime::ui::UiLayoutSceneSnapshot ui_editor_layout_snapshot_;
    std::vector<sentwin::runtime::ui::UiSolidRectVisual> ui_editor_image_visuals_;
    std::vector<sentwin::runtime::ui::UiTextVisual> ui_editor_text_visuals_;
    std::uint64_t ui_editor_source_generation_ = 0;
    sentwin::editor::UIEditorPreviewFonts::Paths ui_editor_font_paths_;
    std::string ui_editor_font_stamp_;
    double ui_editor_font_poll_time_ = 0;
    std::optional<sentwin::editor::UIEditorCreationTarget> ui_editor_creation_popup_target_;
    sentwin::editor::UIEditorPreview ui_editor_preview_;
    sentwin::editor::UIEditorPreviewFonts ui_editor_fonts_;
    std::uint64_t ui_editor_font_generation_ = 0;
    sentwin::editor::UIEditorViewport ui_editor_viewport_;
    GameObjectId ui_editor_viewport_canvas_;
    int ui_editor_pan_button_ = -1;
    GameObjectId ui_editor_drag_object_;
    sentwin::editor::UIEditorRectDrag ui_editor_rect_drag_;
    sentwin::editor::UIEditorSnapSettings ui_editor_snap_settings_;
    sentwin::runtime::ui::UiCalculatedRect ui_editor_drag_parent_{};
    sentwin::runtime::ui::UiRectData ui_editor_drag_before_rect_{};
    std::vector<sentwin::runtime::ui::UiCalculatedRect> ui_editor_alignment_rects_;
    GameObjectId ui_editor_nudge_object_;
    sentwin::editor::UIEditorRectResize ui_editor_rect_resize_;
    int ui_editor_resize_handle_ = -1;
    ImVec2 ui_editor_drag_workspace_origin_{}, ui_editor_drag_workspace_size_{};
    sentwin::runtime::ui::UiVec2 ui_editor_drag_view_origin_{}, ui_editor_drag_resolution_{};
    float ui_editor_drag_zoom_ = 1;
    bool ui_editor_navigation_visible_ = false;
    bool ui_editor_navigation_focused_ = false;
    ImVec2 ui_editor_navigation_min_{}, ui_editor_navigation_max_{};
    std::optional<std::filesystem::path> pending_model_drop_;
    struct PendingModelAssetDrop {
        sentwin::editor::ModelAssetDrag asset;
        sentwin::editor::EditorCommandScope scope;
        sentwin::editor::ModelDropLocation location;
        std::optional<glm::vec3> world_position;
    };
    std::optional<PendingModelAssetDrop> pending_model_asset_drop_;
    sentwin::editor::EditorSceneDocumentState scene_document_;
    sentwin::editor::SceneRevisionState scene_revision_;
    std::array<char, 128> new_scene_name_buffer_{"New Scene"};
    bool new_scene_popup_requested_ = false;
    bool unsaved_scene_popup_requested_ = false;
    PendingSceneAction pending_scene_action_ = PendingSceneAction::None;
    std::filesystem::path pending_scene_path_;
    bool close_confirmed_ = false;
};
