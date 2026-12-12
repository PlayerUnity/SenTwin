#pragma once

#include "GameObjectId.h"
#include "Transform.h"
#include "ModelInitialCoverage.h"
#include "ModelRuntimeResourceReferences.h"
#include "ModelMaterialSlot.h"
#include "../assets/material/CpuMaterialAsset.h"
#include "../assets/model/ModelAsset.h"
#include "../assets/texture/TextureAsset.h"
#include "../assets/model/MeshRenderMetadata.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
#include <tuple>

namespace sentwin::assets { struct SkeletonAsset; struct AnimationAsset; }

struct ModelInstanceMeshBinding {
    AssetHandle mesh_ref;
    std::shared_ptr<const sentwin::assets::MeshRenderMetadata> metadata;
    // Artifact format version + content hash, never a backend pointer/handle.
    std::string content_version;
    std::shared_ptr<const sentwin::assets::MeshAsset> skin_source;
};

struct ModelInstanceTextureUv {
    uint32_t texcoord_set = 0;
    glm::mat3 transform{1.0f};
    bool operator==(const ModelInstanceTextureUv&) const = default;
};

struct ModelInstanceMaterial {
    bool operator==(const ModelInstanceMaterial&) const = default;
    glm::vec4 base_color{1.0f};
    float metallic = 0.0f;
    float roughness = 0.5f;
    sentwin::assets::AlphaMode alpha_mode = sentwin::assets::AlphaMode::Opaque;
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
    glm::vec3 emissive{0.0f};
    float normal_scale=1.0f,occlusion_strength=1.0f;
};

void append_model_material_texture_references(const ModelInstanceMaterial& material,
    std::vector<ModelRuntimeResourceKey>& resources);

ModelInstanceMaterial resolve_model_material(const sentwin::assets::MaterialAsset&);

struct ModelInstanceNode {
    std::string name;
    uint32_t parent_index = sentwin::assets::kInvalidModelNodeIndex;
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
    std::shared_ptr<const sentwin::assets::ModelAsset> model;
    std::unordered_map<std::string, ModelInstanceMeshBinding> meshes;
    std::vector<std::shared_ptr<sentwin::assets::MaterialAsset>> materials;
    std::map<std::string, sentwin::assets::MaterialAsset> source_materials;
    std::vector<std::shared_ptr<sentwin::assets::TextureAsset>> textures;
    Transform transform;
    bool active = true;
    GameObjectId game_object_id;
    GameObjectId parent_id;
    bool transform_is_local = false;
    std::string artifact_content_hash;
    std::shared_ptr<const sentwin::assets::SkeletonAsset> skeleton;
    std::vector<std::shared_ptr<const sentwin::assets::AnimationAsset>> animations;
};

struct ModelMaterialSlot {
    std::string id, node_path, mesh_uuid, source_name;
    uint32_t node_index=0, submesh_index=0; // runtime lookup/display only
    AssetHandle source_material;
    bool bindable=false;
};

class ModelInstance {
public:
    static std::unique_ptr<ModelInstance> create(
        ModelInstanceCreateInfo create_info,
        std::string* error = nullptr);
    std::unique_ptr<ModelInstance> clone(std::string name) const;
    std::unique_ptr<ModelInstance> clone_for_owner(std::string name,
        const GameObjectId& owner, const GameObjectId& parent) const;

    bool update_world_transforms();
    // Publish the pose computed on a copy of this same instance.
    void adopt_prepared_pose(ModelInstance& prepared) noexcept;
    const std::vector<uint32_t>& last_updated_nodes() const {
        return last_updated_nodes_;
    }
    uint64_t update_generation() const { return update_generation_; }
    uint64_t resource_binding_version() const { return resource_binding_version_; }
    uint64_t material_generation() const { return material_generation_; }
    bool publish_material(const std::string& uuid,const sentwin::assets::MaterialAsset&);
    const std::vector<ModelMaterialSlot>& material_slots() const { return material_slots_; }
    const ModelMaterialSlot* material_slot(const std::string& id) const;
    const sentwin::assets::MaterialAsset* source_material(const std::string& slot) const;
    bool set_material_overrides(const ModelMaterialOverrides&);
    void append_material_texture_references(std::vector<ModelRuntimeResourceKey>&) const;
    const ModelInstanceMaterial& material(uint32_t node, const std::string& mesh, uint32_t submesh,
        const AssetHandle& fallback) const;
    const std::string& material_source_uuid(uint32_t node, const std::string& mesh, uint32_t submesh,
        const AssetHandle& fallback) const;
    const std::map<std::string,std::string>& material_remaps() const {return material_remaps_;}
    const std::string& material_source_uuid(const AssetHandle& slot) const {
        const auto i=material_remaps_.find(slot.uuid);return i==material_remaps_.end()?slot.uuid:i->second;
    }
    // Resolved materials are derived snapshots. Publication changes their own
    // generation, never geometry/resource binding identity or authoring state.
    uint64_t visibility_material_signature() const;
    // Call after changing mesh/texture membership, never for a Transform edit.
    void mark_resource_bindings_changed() { resource_binding_version_ = next_model_resource_binding_version(); }

    const AssetHandle& model_ref() const { return model_ref_; }
    const std::string& artifact_content_hash() const { return artifact_content_hash_; }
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
    const std::vector<std::shared_ptr<sentwin::assets::TextureAsset>>& textures() const {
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
    mutable uint64_t visibility_material_generation_ = 0;
    mutable uint64_t visibility_material_signature_ = 0;
    AssetHandle model_ref_;
    std::string artifact_content_hash_;
    std::string name_;
    bool active_ = true;
    bool runtime_detached_ = false;
    GameObjectId game_object_id_;
    GameObjectId requested_parent_id_;
    bool requested_transform_is_local_ = false;
    Transform transform_;
    glm::mat4 cached_instance_transform_{1.0f};
    bool instance_transform_initialized_ = false;
    uint32_t root_node_ = sentwin::assets::kInvalidModelNodeIndex;
    std::vector<ModelInstanceNode> nodes_;
    std::unordered_map<std::string, ModelInstanceMaterial> materials_;
    std::map<std::string,std::string> material_remaps_;
    std::map<std::string,sentwin::assets::MaterialAsset> source_materials_;
    std::vector<ModelMaterialSlot> material_slots_;
    std::map<std::tuple<uint32_t,std::string,uint32_t>,size_t,std::less<>> material_slot_lookup_;
    ModelMaterialOverrides object_material_overrides_;
    uint64_t material_generation_=1;
    std::vector<std::shared_ptr<sentwin::assets::TextureAsset>> textures_;
    ModelInitialCoverage initial_coverage_;
    std::vector<uint32_t> last_updated_nodes_;
    uint64_t update_generation_ = 1;
    uint64_t resource_binding_version_ = next_model_resource_binding_version();
};
