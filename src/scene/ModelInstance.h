#pragma once

#include "GameObjectId.h"
#include "Transform.h"
#include "ModelInitialCoverage.h"
#include "ModelRuntimeResourceReferences.h"
#include "../assets/material/CpuMaterialAsset.h"
#include "../assets/model/ModelAsset.h"
#include "../assets/texture/TextureAsset.h"
#include "../rhi/vulkan/GpuMesh.h"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct ModelInstanceMeshBinding {
    AssetHandle mesh_ref;
    std::shared_ptr<nexus::rhi::vulkan::GpuMesh> gpu_mesh;
};

struct ModelInstanceTextureUv {
    uint32_t texcoord_set = 0;
    glm::mat3 transform{1.0f};
};

struct ModelInstanceMaterial {
    glm::vec4 base_color{1.0f};
    float metallic = 0.0f;
    float roughness = 0.5f;
    nexus::assets::AlphaMode alpha_mode = nexus::assets::AlphaMode::Opaque;
    float alpha_cutoff = 0.5f;
    bool double_sided = false;
    bool use_vertex_colors = false;
    AssetHandle base_color_texture_ref;
    ModelInstanceTextureUv base_color_uv;
    AssetHandle normal_texture_ref;
    ModelInstanceTextureUv normal_uv;
    AssetHandle metallic_texture_ref;
    ModelInstanceTextureUv metallic_uv;
    AssetHandle roughness_texture_ref;
    ModelInstanceTextureUv roughness_uv;
    bool packed_metallic_roughness = false;
    AssetHandle occlusion_texture_ref;
    ModelInstanceTextureUv occlusion_uv;
    AssetHandle emissive_texture_ref;
    ModelInstanceTextureUv emissive_uv;
};

struct ModelInstanceNode {
    std::string name;
    uint32_t parent_index = nexus::assets::kInvalidModelNodeIndex;
    std::vector<uint32_t> children;
    glm::mat4 local_transform{1.0f};
    glm::mat4 world_transform{1.0f};
    Aabb local_bounds;
    Aabb world_bounds;
    Aabb hierarchy_world_bounds;
    bool transform_dirty = true;
    bool world_transform_dirty = true;
    bool bounds_dirty = true;
    uint64_t transform_generation = 1;
    uint64_t world_transform_generation = 1;
    uint64_t bounds_generation = 1;
    std::string source_node_path;
    std::vector<ModelInstanceMeshBinding> meshes;

    void mark_transform_dirty() {
        transform_dirty = true;
        world_transform_dirty = true;
        bounds_dirty = true;
    }
    void mark_bounds_dirty() { bounds_dirty = true; }

private:
    friend class ModelInstance;
    glm::mat4 cached_local_transform{1.0f};
};

struct ModelInstanceCreateInfo {
    std::shared_ptr<const nexus::assets::ModelAsset> model;
    std::unordered_map<std::string,
        std::shared_ptr<nexus::rhi::vulkan::GpuMesh>> gpu_meshes;
    std::vector<std::shared_ptr<nexus::assets::MaterialAsset>> materials;
    std::vector<std::shared_ptr<nexus::assets::TextureAsset>> textures;
    Transform transform;
    bool active = true;
    GameObjectId game_object_id;
    GameObjectId parent_id;
    bool transform_is_local = false;
};

class ModelInstance {
public:
    static std::unique_ptr<ModelInstance> create(
        ModelInstanceCreateInfo create_info,
        std::string* error = nullptr);
    std::unique_ptr<ModelInstance> clone(std::string name) const;

    bool update_world_transforms();
    const std::vector<uint32_t>& last_updated_nodes() const {
        return last_updated_nodes_;
    }
    uint64_t update_generation() const { return update_generation_; }
    uint64_t resource_binding_version() const { return resource_binding_version_; }
    // Materials are immutable after creation; replacement/clone has a distinct
    // binding version. Cache only the numeric signature, not resource ownership.
    uint64_t visibility_material_signature() const;
    // Call after changing mesh/texture membership, never for a Transform edit.
    void mark_resource_bindings_changed() { resource_binding_version_ = next_model_resource_binding_version(); }

    const AssetHandle& model_ref() const { return model_ref_; }
    const std::string& name() const { return name_; }
    void set_name(std::string name) {
        if (name_ == name) return;
        name_ = std::move(name);
        ++update_generation_;
    }
    bool active() const { return active_; }
    void set_active(bool active) {
        if (active_ == active) return;
        active_ = active;
        ++update_generation_;
    }
    bool runtime_detached() const { return runtime_detached_; }
    void set_runtime_detached(bool detached) {
        runtime_detached_ = detached;
    }
    const GameObjectId& game_object_id() const {
        return game_object_id_;
    }
    const GameObjectId& requested_parent_id() const {
        return requested_parent_id_;
    }
    bool requested_transform_is_local() const {
        return requested_transform_is_local_;
    }
    Transform& transform() { return transform_; }
    const Transform& transform() const { return transform_; }
    uint32_t root_node() const { return root_node_; }
    std::vector<ModelInstanceNode>& nodes() { return nodes_; }
    const std::vector<ModelInstanceNode>& nodes() const { return nodes_; }
    const ModelInstanceMaterial& material(
        const AssetHandle& material_ref) const;
    const std::unordered_map<std::string, ModelInstanceMaterial>& materials() const {
        return materials_;
    }
    const std::vector<std::shared_ptr<nexus::assets::TextureAsset>>& textures() const {
        return textures_;
    }
    bool render_ready() const {
        return initial_coverage_.render_ready();
    }
    ModelInitialLoadState initial_load_state() const {
        return initial_coverage_.state();
    }
    InitialCoverageMode initial_coverage_mode() const {
        return initial_coverage_.mode();
    }
    float initial_load_progress() const {
        return initial_coverage_.progress();
    }
    bool mark_initial_chunk_resident(
        const std::string& mesh_uuid,
        uint32_t chunk_index,
        uint32_t lod) {
        return initial_coverage_.mark_resident(
            mesh_uuid, chunk_index, lod);
    }
    void fail_initial_load(std::string error) {
        initial_coverage_.fail(std::move(error));
    }
    void cancel_initial_load() { initial_coverage_.cancel(); }

private:
    mutable uint64_t visibility_material_version_ = 0;
    mutable uint64_t visibility_material_signature_ = 0;
    AssetHandle model_ref_;
    std::string name_;
    bool active_ = true;
    bool runtime_detached_ = false;
    GameObjectId game_object_id_;
    GameObjectId requested_parent_id_;
    bool requested_transform_is_local_ = false;
    Transform transform_;
    glm::mat4 cached_instance_transform_{1.0f};
    bool instance_transform_initialized_ = false;
    uint32_t root_node_ = nexus::assets::kInvalidModelNodeIndex;
    std::vector<ModelInstanceNode> nodes_;
    std::unordered_map<std::string, ModelInstanceMaterial> materials_;
    std::vector<std::shared_ptr<nexus::assets::TextureAsset>> textures_;
    ModelInitialCoverage initial_coverage_;
    std::vector<uint32_t> last_updated_nodes_;
    uint64_t update_generation_ = 1;
    uint64_t resource_binding_version_ = next_model_resource_binding_version();
};
