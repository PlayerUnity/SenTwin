#pragma once

#include "GameObjectId.h"
#include "Transform.h"
#include "ModelInitialCoverage.h"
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
    std::string source_node_path;
    std::vector<ModelInstanceMeshBinding> meshes;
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

    void update_world_transforms();

    const AssetHandle& model_ref() const { return model_ref_; }
    const std::string& name() const { return name_; }
    void set_name(std::string name) { name_ = std::move(name); }
    bool active() const { return active_; }
    void set_active(bool active) { active_ = active; }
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
    AssetHandle model_ref_;
    std::string name_;
    bool active_ = true;
    bool runtime_detached_ = false;
    GameObjectId game_object_id_;
    GameObjectId requested_parent_id_;
    bool requested_transform_is_local_ = false;
    Transform transform_;
    uint32_t root_node_ = nexus::assets::kInvalidModelNodeIndex;
    std::vector<ModelInstanceNode> nodes_;
    std::unordered_map<std::string, ModelInstanceMaterial> materials_;
    std::vector<std::shared_ptr<nexus::assets::TextureAsset>> textures_;
    ModelInitialCoverage initial_coverage_;
};
