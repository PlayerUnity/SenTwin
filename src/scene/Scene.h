#pragma once
#include <span>

#include "../assets/AssetManager.h"
#include "CameraObject.h"
#include "CameraComponent.h"
#include "BehaviorComponent.h"
#include "ComponentProperty.h"
#include "DirectionalLightComponent.h"
#include "GameObjectContainer.h"
#include "GameObjectSnapshot.h"
#include "GameObjectSubtreeSnapshot.h"
#include "LightObject.h"
#include "ModelInstance.h"
#include "PrefabData.h"
#include "ModelComponent.h"
#include "MeshRendererComponent.h"
#include "SceneRenderData.h"
#include "ViewDisplaySettings.h"
#include "SceneComponentMutation.h"
#include "TransformComponent.h"
#include "../VulkanCommon.h"
#include "../runtime/ui/UITextEditGeometry.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace sentwin::scene {
class SceneRestoreTransaction;
class PrefabInstanceSyncService;
class PreparedModelPrefabSync;
class PreparedPrefabCameraSync;
class PreparedPrefabMaterialSync;
class LegacyModelConversion;
struct PreparedPrefabInstance;
}

class Scene {
public:
    const sentwin::scene::ViewDisplaySettings& display_settings() const noexcept { return display_settings_; }
    bool set_display_settings(const sentwin::scene::ViewDisplaySettings& value) {
        if (!sentwin::scene::valid_display_settings(value)) return false;
        display_settings_ = value; // no geometry/cache invalidation or automatic disk IO
        return true;
    }
    void set_project_context(const sentwin::core::ProjectContext& context) {
        project_context_ = context;
    }
    struct ModelInstanceDeletionContext {
        GameObjectId game_object_id;
        std::string model_uuid;
        std::string instance_name;
        std::vector<std::string> mesh_uuids;
        bool detach_all_model_instances = false;
        size_t cleanup_queued = 0;
        uint64_t cleanup_queued_bytes = 0;
    };
    using ModelInstanceDeletionObserver = std::function<void(
        bool before,
        ModelInstanceDeletionContext&,
        double elapsed_milliseconds)>;

    struct PendingModelInstance {
        AssetHandle model_ref;
        std::string name;
        Transform transform;
        bool active = true;
        GameObjectId game_object_id;
        GameObjectId parent_id;
        bool transform_is_local = false;
        uint64_t runtime_generation = 0;
    };
    using MissingModelInstance = PendingModelInstance;
    // Temporary startup content for the renderer prototype.
    // Later this should move to a project loader or editor scene builder.
    void create_default_scene(VkPhysicalDevice physical_device, VkDevice device);
    void initialize_asset_manager();
    void initialize_asset_registry();
    void initialize_artifact_registry();
    void create_empty_scene();
    void cleanup();
    void update(float time);

    GameObject& create_game_object(std::string name = "GameObject");
    std::string make_unique_game_object_name(
        const std::string& base_name) const;
    std::string make_unique_duplicate_name(
        const std::string& source_name) const;
    GameObject& create_game_object_for_snapshot(
        std::string name, GameObjectId id, std::size_t insertion_index);
    GameObject* restore_subtree_object(const std::string& name, const GameObjectId& id,
        const GameObjectId& parent_id, std::size_t sibling_index);
    bool set_game_object_parent_at(
        const GameObjectId& child_id, const GameObjectId& parent_id,
        std::size_t sibling_index);
    std::optional<sentwin::scene::GameObjectHierarchyLocation>
        game_object_hierarchy_location(const GameObjectId& id) const;
    std::optional<sentwin::scene::GameObjectReparentPlan>
        plan_game_object_reparent(
            const sentwin::scene::GameObjectReparentRequest& request) const;
    bool apply_game_object_reparent(
        const sentwin::scene::GameObjectReparentRequest& request,
        sentwin::scene::GameObjectReparentPlan* applied_plan = nullptr);
    std::optional<sentwin::scene::GameObjectHierarchyLocation>
        query_hierarchy_location(const GameObjectId& id) const;
    std::optional<sentwin::scene::GameObjectReparentPlan> can_reparent(
        const sentwin::scene::GameObjectReparentRequest& request);
    std::optional<sentwin::scene::GameObjectReparentPlan> reparent_game_object(
        const sentwin::scene::GameObjectReparentRequest& request);
    bool restore_hierarchy_location(
        const GameObjectId& object_id,
        const sentwin::scene::GameObjectHierarchyLocation& location,
        bool keep_world_transform);
    std::size_t game_object_index(const GameObjectId& id) const;
    void resolve_restored_asset_references(const GameObjectId& root_id);
    GameObjectSnapshot make_game_object_snapshot(
        GameObjectSnapshotKind kind,
        const GameObjectId& parent_id = {}) const;
    bool restore_game_object_snapshot(
        const GameObjectSnapshot& snapshot,
        std::string* error = nullptr);
    std::optional<GameObjectSnapshot> capture_game_object_subtree(
        const GameObjectId& id) const;
    bool remove_game_object_for_command(const GameObjectId& id);
    bool create_runtime_game_object(
        const GameObjectId& id, const std::string& name,
        const GameObjectId& parent_id, const Transform& local_transform,
        bool active);
    bool destroy_runtime_game_object(const GameObjectId& id);
    bool set_runtime_game_object_active(const GameObjectId& id, bool active);
    bool set_runtime_game_object_transform(
        const GameObjectId& id, const Transform& local_transform);
    bool set_runtime_rigidbody_mass(const GameObjectId& id, float mass);
    bool set_runtime_rigidbody_gravity(const GameObjectId& id, bool enabled);
    bool set_runtime_rigidbody_kinematic(const GameObjectId& id, bool enabled);
    // Render-only override; the authoritative Scene Transform and Physics Pose stay unchanged.
    bool set_runtime_render_pose(const GameObjectId& id, const glm::mat4& world_matrix);
    bool set_runtime_behavior_enabled(
        const GameObjectId& id, bool enabled);
    void queue_restored_model_runtime(const GameObjectId& root_id);
    GameObject* game_object(const GameObjectId& id);
    const GameObject* game_object(const GameObjectId& id) const;
    sentwin::scene::SceneComponentMutationResult add_component(
        const GameObjectId& id, ComponentType type);
    sentwin::scene::SceneComponentMutationResult remove_component(
        const GameObjectId& id, ComponentType type);
    sentwin::scene::SceneComponentMutationResult restore_component(
        const GameObjectId& id,
        const sentwin::scene::ComponentSnapshot& snapshot);
    GameObject* duplicate_game_object(const GameObjectId& id);
    bool remove_game_object(const GameObjectId& id);
    bool set_game_object_parent(
        const GameObjectId& child_id,
        const GameObjectId& parent_id = {},
        bool keep_world_transform = false);
    void notify_game_object_changed(const GameObjectId& id);
    bool notify_component_changed(
        const GameObjectId& id,
        ComponentType component_type,
        sentwin::scene::ComponentPropertyChangeImpact impacts);
    void notify_game_object_reparented(
        const sentwin::scene::GameObjectReparentPlan& plan);
    bool game_object_active_in_hierarchy(const GameObjectId& id) const;
    void set_runtime_ui_input_fields(std::vector<sentwin::runtime::ui::UiInputFieldPresentation> values) {
        runtime_ui_input_fields_ = std::move(values);
    }
    const auto& runtime_ui_input_fields() const noexcept { return runtime_ui_input_fields_; }
    void clear_runtime_ui_input_fields() noexcept {
        runtime_ui_input_fields_.clear(); runtime_ui_text_geometry_.clear(); runtime_ui_text_events_.clear();
    }
    void set_runtime_ui_text_geometry(std::vector<sentwin::runtime::ui::UiTextEditGeometry> values,
        sentwin::runtime::ui::UiCanvasRenderMode mode = sentwin::runtime::ui::UiCanvasRenderMode::ScreenSpaceOverlay) {
        std::erase_if(runtime_ui_text_geometry_,[&](const auto& g){return g.render_mode==mode;});
        for(auto& g:values){g.render_mode=mode;runtime_ui_text_geometry_.push_back(std::move(g));}
    }
    const auto& runtime_ui_text_geometry() const noexcept { return runtime_ui_text_geometry_; }
    void set_runtime_ui_text_events(std::vector<sentwin::runtime::ui::UiInputFieldEvent> values) {
        runtime_ui_text_events_ = std::move(values);
    }
    const auto& runtime_ui_text_events() const noexcept { return runtime_ui_text_events_; }
    void blur_runtime_ui_input_fields() noexcept {
        for (auto& field : runtime_ui_input_fields_) field.blur();
    }
    void set_runtime_ui_button_presentation(
        std::vector<sentwin::runtime::ui::UiButtonPresentation> values) {
        runtime_ui_button_presentation_ = std::move(values);
    }
    void clear_runtime_ui_button_presentation() noexcept {
        runtime_ui_button_presentation_.clear();
    }
    bool set_runtime_outline(const GameObjectId& id, glm::vec4 color, glm::vec3 center, glm::vec3 half_size);
    struct RuntimeOutline { GameObjectId object; glm::vec4 color{0}; glm::vec3 center{}, half_size{}; };
    const RuntimeOutline& runtime_outline() const noexcept { return runtime_outline_; }
    const std::vector<sentwin::runtime::ui::UiButtonPresentation>&
        runtime_ui_button_presentation() const noexcept {
        return runtime_ui_button_presentation_;
    }
    bool set_game_object_layer(const GameObjectId& id, std::uint8_t layer);
    const std::vector<std::unique_ptr<GameObject>>& game_objects() const;
    // Runtime-only reconciliation. It preserves the serialized UUID and does
    // not create a Scene command/undo entry.
    std::size_t mark_script_asset_missing(
        const std::string& script_asset_uuid,
        std::string diagnostic = "Script Asset was deleted");
    const SceneRenderData& extract_render_data() const;

    CameraObject& game_camera();
    const CameraObject& game_camera() const;
    LightObject& directional_light();
    const LightObject& directional_light() const;
    GameObject* game_object_for_camera();
    const GameObject* game_object_for_camera() const;
    GameObject* game_object_for_directional_light();
    const GameObject* game_object_for_directional_light() const;
    void sync_camera_from_game_object();
    void sync_game_object_from_camera();
    void sync_directional_light_from_game_object();
    void sync_game_object_from_directional_light();

    GameObject& create_primitive_object(PrimitiveMeshType type);
    bool assign_material_asset(
        const GameObjectId& object_id,
        const MaterialAsset& material_asset);
    // Resolves the already-persisted MaterialRef UUID for one component slot.
    // Missing/empty references retain their UUID identity and use the default
    // material only as a runtime fallback.
    bool resolve_material_reference_binding(
        const GameObjectId& object_id, std::uint32_t slot_index,
        bool* missing = nullptr);
    bool resolve_model_material_bindings(const GameObjectId& object_id, bool* missing = nullptr);
    bool resolve_embedded_material_bindings(const GameObjectId& object_id, bool* missing = nullptr);
    std::uint64_t material_reference_request_generation(
        const GameObjectId& object_id) const;
    bool resolve_mesh_reference_binding(
        const GameObjectId& object_id, std::uint32_t slot_index,
        std::uint64_t request_generation, bool* missing = nullptr);
    std::uint64_t mesh_reference_request_generation(
        const GameObjectId& object_id) const;
    std::uint64_t material_binding_generation() const {
        return material_binding_generation_;
    }
    bool save_to_file(const std::filesystem::path& path) const;
    bool load_from_file(const std::filesystem::path& path);
    // Same persistent loader, consuming the verified preparation document.
    bool load_from_document(nlohmann::json root, const std::filesystem::path& diagnostic_path);
    // Main-thread, stopped Runtime only. Keep this Scene/AssetManager and its
    // project caches stable; rotate lifetime/scope and adopt unpublished CPU state.
    void replace_runtime_publication(Scene& prepared);
    bool attach_prefab_instance(
        const sentwin::scene::PrefabInstanceIdentity& identity,
        bool missing_prefab = false,
        std::shared_ptr<const sentwin::scene::PrefabData> source_prefab = {},
        std::uint64_t source_generation = 1);
    bool attach_nested_prefab_source(const sentwin::scene::PrefabInstanceIdentity&,
        std::shared_ptr<const sentwin::scene::PrefabData>, std::uint64_t,
        const std::unordered_map<GameObjectId, sentwin::scene::PrefabNodeId>&);
    sentwin::scene::SnapshotResult restore_nested_prefab_instance(const sentwin::scene::PreparedPrefabInstance&);
    bool set_nested_prefab_unpacked(const sentwin::scene::PrefabInstanceIdentity&,
        const sentwin::scene::PrefabInstanceLinks&, bool unpack);
    std::vector<GameObjectId> prefab_instance_roots(
        const std::string& asset_uuid) const;
    void detach_prefab_instance(const GameObjectId& instance_root_id);
    const sentwin::scene::PrefabInstanceLink* prefab_instance_link(
        const GameObjectId& object_id) const;
    bool is_generated_model_prefab_member(const GameObjectId& id) const;
    bool can_edit_model_prefab_hierarchy(const sentwin::scene::GameObjectReparentRequest&) const;
    bool subtree_contains_generated_model_prefab(const GameObjectId& id) const;
    bool set_generated_model_prefab_unpacked(const sentwin::scene::PrefabInstanceIdentity&,
        std::shared_ptr<const sentwin::scene::PrefabData>, uint64_t generation, bool unpack,
        const sentwin::scene::PrefabInstanceLinks* saved = nullptr);
    void capture_generated_prefab_links(sentwin::scene::GameObjectSubtreeSnapshot&) const;
    bool generated_prefab_history_is_current(const sentwin::scene::PrefabInstanceLinks&) const;
    bool restore_generated_prefab_links(const sentwin::scene::PrefabInstanceLinks&);
    bool delete_generated_prefab_subtree(const GameObjectId&);
    bool generated_prefab_owns_mesh_renderer(const GameObjectId&) const;
    void set_generated_prefab_mesh_removed(const GameObjectId&, bool removed);
    const std::string& generated_prefab_sync_error() const { return generated_prefab_sync_error_; }
    bool requires_save_migration() const noexcept {
        return requires_save_migration_;
    }
    void acknowledge_save_migration() noexcept {
        requires_save_migration_ = false;
    }
    static bool validate_scene_file(
        const std::filesystem::path& path,
        std::string* error = nullptr);
    ModelInstance* create_model_instance(
        ModelInstanceCreateInfo create_info,
        std::string* error = nullptr);
    std::vector<std::unique_ptr<ModelInstance>>& model_instances();
    const std::vector<std::unique_ptr<ModelInstance>>& model_instances() const;
    ModelInstance* duplicate_model_instance(const ModelInstance* source);
    bool remove_model_instance(const ModelInstance* instance);
    size_t remove_model_instances(
        const std::string& model_uuid,
        bool mark_missing = true);
    size_t take_last_model_cleanup_queued() {
        return std::exchange(last_model_cleanup_queued_, 0);
    }
    uint64_t take_last_model_cleanup_queued_bytes() {
        return std::exchange(last_model_cleanup_queued_bytes_, 0);
    }
    GameObject* game_object_for_model(ModelInstance* instance);
    const GameObject* game_object_for_model(
        const ModelInstance* instance) const;
    bool sync_model_instance_from_game_object(ModelInstance& instance);
    void sync_game_object_from_model_instance(ModelInstance& instance);
    std::vector<PendingModelInstance> take_pending_model_instances();
    const MeshRendererComponent* embedded_model_renderer(const GameObjectId&) const;
    bool matches_embedded_material_slot(const GameObjectId&, const sentwin::scene::EmbeddedModelSlot&) const;
    std::shared_ptr<const std::vector<glm::mat4>> skin_palette_for(const GameObjectId&,
        const sentwin::scene::EmbeddedModelMesh&, const sentwin::assets::SkeletonAsset&, const AssetHandle&) const;
    ModelInstance* publish_embedded_model(ModelInstanceCreateInfo, std::string generation,
        std::map<std::string, std::vector<std::string>> slots, std::string* error);
    void release_unused_embedded_models();
    void remove_embedded_model(const std::string& model_uuid);
    bool has_embedded_model_resources(const sentwin::scene::EmbeddedModelMesh& binding) const;
    std::span<const std::shared_ptr<const sentwin::assets::AnimationAsset>> model_animation_clips(const GameObjectId&) const;
    bool set_model_animation(const GameObjectId&, std::optional<sentwin::scene::ModelAnimationPlayback>);
    bool set_model_animation_running(const GameObjectId&, bool);
    bool model_animation_running(const GameObjectId&) const;
    std::string model_animation_diagnostic(const GameObjectId&) const;
    uint64_t model_runtime_generation(
        const GameObjectId& game_object_id) const;
    bool detach_model_runtime_for_reference_change(
        const GameObjectId& game_object_id);
    uint64_t queue_model_reference_runtime(
        const GameObjectId& game_object_id);
    void mark_model_missing(PendingModelInstance instance);
    void retry_missing_models();
    const std::vector<MissingModelInstance>& missing_model_instances() const;
    void refresh_material_references();
    void publish_material_updates(); // derived bindings only; no authoring Revision or proxy rebuild
    AssetManager& asset_manager();
    const AssetManager& asset_manager() const;
    uint64_t content_generation() const { return content_generation_; }
    uint64_t camera_generation() const { return camera_generation_; }
    uint64_t lighting_generation() const { return lighting_generation_; }
    uint64_t local_lighting_generation() const { return local_lighting_generation_; }
    uint64_t shadow_settings_generation() const {
        return shadow_settings_generation_;
    }
    uint64_t mesh_renderer_generation() const {
        return mesh_renderer_generation_;
    }
    std::uint32_t mesh_runtime_reference_count(
        const std::string& uuid) const;
    std::uint32_t material_runtime_reference_count(
        const std::string& uuid) const;
    uint64_t lifetime_generation() const {
        return lifetime_generation_;
    }
    std::uint64_t runtime_scene_scope() const noexcept { return render_extraction_scope_; }
    const std::string& runtime_scene_uuid() const noexcept { return runtime_scene_uuid_; }
    void set_runtime_scene_uuid(std::string uuid) { runtime_scene_uuid_ = std::move(uuid); }
    void begin_play_runtime(
        std::uint64_t runtime_epoch,
        std::uint64_t play_session_generation) noexcept;
    void cancel_play_runtime_enter() noexcept;
    void begin_stop_runtime(std::uint64_t invalidated_runtime_epoch) noexcept;
    bool pause_runtime() noexcept;
    bool resume_runtime() noexcept;
    bool step_runtime(float fixed_delta);
    bool runtime_updates_enabled() const noexcept {
        return runtime_updates_enabled_;
    }
    bool runtime_requests_allowed() const noexcept {
        return runtime_requests_allowed_;
    }
    bool runtime_stop_requested() const noexcept {
        return runtime_stop_requested_;
    }
    std::uint64_t runtime_epoch() const noexcept { return runtime_epoch_; }
    std::uint64_t play_session_generation() const noexcept {
        return play_session_generation_;
    }
    bool runtime_paused() const noexcept { return runtime_paused_; }
    std::uint64_t runtime_tick_count() const noexcept {
        return runtime_tick_count_;
    }
    double runtime_elapsed_seconds() const noexcept {
        return runtime_elapsed_seconds_;
    }
    void set_model_instance_deletion_observer(
        ModelInstanceDeletionObserver observer) {
        model_instance_deletion_observer_ = std::move(observer);
    }

    void clear();
private:
    friend class sentwin::scene::SceneRestoreTransaction;
    friend class sentwin::scene::PrefabInstanceSyncService;
    friend class sentwin::scene::PreparedModelPrefabSync;
    friend class sentwin::scene::LegacyModelConversion;
    friend class sentwin::scene::PreparedPrefabCameraSync;
    bool load_unpublished_document(nlohmann::json root, const std::filesystem::path& path);
    friend class sentwin::scene::PreparedPrefabMaterialSync;
    sentwin::core::ProjectContext project_context_;
    CameraObject create_default_game_camera() const;
    PrimitiveMeshType primitive_type_from_string(const std::string& value) const;
    std::string primitive_type_to_string(PrimitiveMeshType type) const;
    std::string make_unique_name(const std::string& base_name) const;
    bool restore_game_object_snapshot_recursive(
        const GameObjectSnapshot& snapshot,
        std::string* error);
    GameObject& attach_model_game_object(ModelInstance& instance);
    GameObject& attach_pending_model_game_object(
        PendingModelInstance& pending);
    void invalidate_model_runtime_request(
        const GameObjectId& game_object_id);
    bool sync_model_instances_in_subtree(const GameObjectId& root_id);
    bool subtree_has_local_light(const GameObjectId& root_id) const;
    void patch_cached_local_lights(const GameObjectId& id, const glm::mat4* world_matrix);
    void notify_component_structure_changed(
        const GameObjectId& object_id, ComponentType component_type);
    void reconcile_camera_selection();
    void reconcile_directional_light_selection();
    void tick_scene_state(float delta_time);
    void tick_model_animations(float delta_time);
    glm::mat4 model_animation_world(const GameObject&, const TransformComponent&) const;
    void refresh_mesh_renderer_runtime_references(
        const GameObjectId& object_id);
    void detach_mesh_renderer_runtime_references(
        const GameObjectId& object_id);
    GameObject& attach_camera_game_object();
    GameObject& attach_directional_light_game_object();

private:
    struct PendingParentBinding {
        GameObjectId child_id;
        GameObjectId parent_id;
        bool keep_world_transform = true;
    };
    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    AssetManager asset_manager_;
    std::string runtime_scene_uuid_;
    GameObjectContainer game_objects_;
    sentwin::scene::ViewDisplaySettings display_settings_;
    CameraObject game_camera_;
    LightObject directional_light_;
    std::vector<std::unique_ptr<ModelInstance>> model_instances_;
    std::vector<PendingModelInstance> pending_model_instances_;
    std::vector<MissingModelInstance> missing_model_instances_;
    std::unordered_map<GameObjectId, uint64_t> model_runtime_generations_;
    std::unordered_map<GameObjectId, uint64_t> mesh_reference_generations_;
    std::unordered_map<GameObjectId, uint64_t>
        material_reference_generations_;
    std::unordered_map<GameObjectId, std::string>
        mesh_renderer_mesh_runtime_refs_;
    std::unordered_map<GameObjectId, std::string>
        mesh_renderer_material_runtime_refs_;
    std::unordered_map<std::string, std::uint32_t>
        mesh_runtime_reference_counts_;
    std::unordered_map<std::string, std::uint32_t>
        material_runtime_reference_counts_;
    sentwin::scene::PrefabInstanceLinks prefab_instance_links_;
    std::string generated_prefab_sync_error_;
    std::vector<PendingParentBinding> pending_parent_bindings_;
    // Transient render presentation: stable IDs and values, never serialized.
    std::vector<sentwin::runtime::ui::UiButtonPresentation> runtime_ui_button_presentation_;
    RuntimeOutline runtime_outline_;
    std::vector<sentwin::runtime::ui::UiInputFieldPresentation> runtime_ui_input_fields_;
    std::vector<sentwin::runtime::ui::UiTextEditGeometry> runtime_ui_text_geometry_;
    std::vector<sentwin::runtime::ui::UiInputFieldEvent> runtime_ui_text_events_;
    ModelInstanceDeletionObserver model_instance_deletion_observer_;
    size_t last_model_cleanup_queued_ = 0;
    uint64_t last_model_cleanup_queued_bytes_ = 0;
    uint64_t content_generation_ = 1;
    struct EmbeddedModelResources {
        std::shared_ptr<ModelInstance> resources;
        std::unordered_map<std::string, ModelInstanceMeshBinding> meshes;
        std::map<std::string, std::vector<std::string>> slots;
        std::shared_ptr<const sentwin::assets::SkeletonAsset> skeleton;
        std::vector<std::shared_ptr<const sentwin::assets::AnimationAsset>> animations;
    };
    std::map<std::pair<std::string, std::string>, EmbeddedModelResources> embedded_models_;
    struct ModelAnimationState {
        double seconds = 0;
        bool running = false;
        std::string diagnostic;
        std::unordered_map<GameObjectId, glm::mat4> local_pose;
    };
    std::unordered_map<GameObjectId, ModelAnimationState> model_animation_state_;
    uint64_t render_extraction_scope_ = next_scene_render_scope();
    uint64_t camera_generation_ = 1;
    uint64_t lighting_generation_ = 1;
    uint64_t local_lighting_generation_ = 1;
    uint64_t shadow_settings_generation_ = 1;
    uint64_t mesh_renderer_generation_ = 1;
    uint64_t material_binding_generation_ = 1;
    uint64_t lifetime_generation_ = 1;
    mutable SceneRenderData render_data_cache_;
    mutable bool render_data_cache_dirty_ = true;
    bool requires_save_migration_ = false;
    std::uint64_t runtime_epoch_ = 0;
    std::uint64_t play_session_generation_ = 0;
    bool runtime_updates_enabled_ = false;
    bool runtime_requests_allowed_ = true;
    bool runtime_stop_requested_ = false;
    bool runtime_paused_ = false;
    std::uint64_t runtime_tick_count_ = 0;
    double runtime_elapsed_seconds_ = 0.0;
};
