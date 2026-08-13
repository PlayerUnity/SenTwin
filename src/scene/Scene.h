#pragma once

#include "../assets/AssetManager.h"
#include "CameraObject.h"
#include "CameraComponent.h"
#include "DirectionalLightComponent.h"
#include "GameObjectContainer.h"
#include "GameObjectSnapshot.h"
#include "LightObject.h"
#include "ModelInstance.h"
#include "ModelComponent.h"
#include "MeshRendererComponent.h"
#include "SceneRenderData.h"
#include "TransformComponent.h"
#include "../VulkanCommon.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

class Scene {
public:
    void set_project_context(const nexus::core::ProjectContext& context) {
        project_context_ = context;
    }
    struct ModelInstanceDeletionContext {
        GameObjectId game_object_id;
        std::string model_uuid;
        std::string instance_name;
        std::vector<std::string> mesh_uuids;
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
    GameObjectSnapshot make_game_object_snapshot(
        GameObjectSnapshotKind kind,
        const GameObjectId& parent_id = {}) const;
    bool restore_game_object_snapshot(
        const GameObjectSnapshot& snapshot,
        std::string* error = nullptr);
    std::optional<GameObjectSnapshot> capture_game_object_subtree(
        const GameObjectId& id) const;
    bool remove_game_object_for_command(const GameObjectId& id);
    GameObject* game_object(const GameObjectId& id);
    const GameObject* game_object(const GameObjectId& id) const;
    GameObject* duplicate_game_object(const GameObjectId& id);
    bool remove_game_object(const GameObjectId& id);
    bool set_game_object_parent(
        const GameObjectId& child_id,
        const GameObjectId& parent_id = {},
        bool keep_world_transform = false);
    void notify_game_object_changed(const GameObjectId& id);
    bool game_object_active_in_hierarchy(const GameObjectId& id) const;
    const std::vector<std::unique_ptr<GameObject>>& game_objects() const;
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
    bool save_to_file(const std::filesystem::path& path) const;
    bool load_from_file(const std::filesystem::path& path);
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
    void mark_model_missing(PendingModelInstance instance);
    void retry_missing_models();
    const std::vector<MissingModelInstance>& missing_model_instances() const;
    void refresh_material_references();
    AssetManager& asset_manager();
    const AssetManager& asset_manager() const;
    uint64_t content_generation() const { return content_generation_; }
    uint64_t lifetime_generation() const {
        return lifetime_generation_;
    }
    void set_model_instance_deletion_observer(
        ModelInstanceDeletionObserver observer) {
        model_instance_deletion_observer_ = std::move(observer);
    }

    void clear();
private:
    nexus::core::ProjectContext project_context_;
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
    GameObjectContainer game_objects_;
    CameraObject game_camera_;
    LightObject directional_light_;
    std::vector<std::unique_ptr<ModelInstance>> model_instances_;
    std::vector<PendingModelInstance> pending_model_instances_;
    std::vector<MissingModelInstance> missing_model_instances_;
    std::vector<PendingParentBinding> pending_parent_bindings_;
    ModelInstanceDeletionObserver model_instance_deletion_observer_;
    size_t last_model_cleanup_queued_ = 0;
    uint64_t last_model_cleanup_queued_bytes_ = 0;
    uint64_t content_generation_ = 1;
    uint64_t lifetime_generation_ = 1;
    mutable SceneRenderData render_data_cache_;
    mutable bool render_data_cache_dirty_ = true;
};
