#pragma once

#include "../assets/AssetManager.h"
#include "CameraObject.h"
#include "LightObject.h"
#include "ModelInstance.h"
#include "RenderObject.h"
#include "../VulkanCommon.h"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <vector>

class Scene {
public:
    struct PendingModelInstance {
        AssetHandle model_ref;
        std::string name;
        Transform transform;
    };
    using MissingModelInstance = PendingModelInstance;
    // Temporary startup content for the renderer prototype.
    // Later this should move to a project loader or editor scene builder.
    void create_default_scene(VkPhysicalDevice physical_device, VkDevice device);
    void cleanup();
    void update(float time);

    std::vector<RenderObject>& render_objects();
    const std::vector<RenderObject>& render_objects() const;
    CameraObject& game_camera();
    const CameraObject& game_camera() const;
    LightObject& directional_light();
    const LightObject& directional_light() const;

    size_t render_object_count() const;
    RenderObject* render_object_at(size_t index);
    const RenderObject* render_object_at(size_t index) const;

    size_t create_primitive_object(PrimitiveMeshType type);
    size_t duplicate_render_object(size_t index);
    bool remove_render_object(size_t index);
    bool assign_material_asset(size_t index, const MaterialAsset& material_asset);
    bool save_to_file(const std::filesystem::path& path) const;
    bool load_from_file(const std::filesystem::path& path);
    ModelInstance* create_model_instance(
        ModelInstanceCreateInfo create_info,
        std::string* error = nullptr);
    std::vector<std::unique_ptr<ModelInstance>>& model_instances();
    const std::vector<std::unique_ptr<ModelInstance>>& model_instances() const;
    size_t remove_model_instances(const std::string& model_uuid);
    std::vector<PendingModelInstance> take_pending_model_instances();
    void mark_model_missing(PendingModelInstance instance);
    void retry_missing_models();
    const std::vector<MissingModelInstance>& missing_model_instances() const;
    void refresh_material_references();
    AssetManager& asset_manager();
    const AssetManager& asset_manager() const;

    void clear();
    void reserve_render_objects(size_t count);
    void add_render_object(RenderObject object);

private:
    RenderObject create_render_object(
        PrimitiveMeshType type,
        const std::string& name);
    CameraObject create_default_game_camera() const;
    PrimitiveMeshType primitive_type_from_string(const std::string& value) const;
    std::string primitive_type_to_string(PrimitiveMeshType type) const;
    std::string make_unique_name(const std::string& base_name) const;
    void destroy_render_object(RenderObject& object) const;

private:
    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    AssetManager asset_manager_;
    CameraObject game_camera_;
    LightObject directional_light_;
    std::vector<RenderObject> render_objects_;
    std::vector<std::unique_ptr<ModelInstance>> model_instances_;
    std::vector<PendingModelInstance> pending_model_instances_;
    std::vector<MissingModelInstance> missing_model_instances_;
};
