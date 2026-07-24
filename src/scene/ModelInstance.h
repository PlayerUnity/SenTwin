#pragma once

#include "Transform.h"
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

struct ModelInstanceMaterial {
    glm::vec4 base_color{1.0f};
    float metallic = 0.0f;
    float roughness = 0.5f;
    nexus::assets::AlphaMode alpha_mode = nexus::assets::AlphaMode::Opaque;
    float alpha_cutoff = 0.5f;
    bool double_sided = false;
    AssetHandle base_color_texture_ref;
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
};

class ModelInstance {
public:
    static std::unique_ptr<ModelInstance> create(
        ModelInstanceCreateInfo create_info,
        std::string* error = nullptr);

    void update_world_transforms();

    const AssetHandle& model_ref() const { return model_ref_; }
    const std::string& name() const { return name_; }
    void set_name(std::string name) { name_ = std::move(name); }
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

private:
    AssetHandle model_ref_;
    std::string name_;
    Transform transform_;
    uint32_t root_node_ = nexus::assets::kInvalidModelNodeIndex;
    std::vector<ModelInstanceNode> nodes_;
    std::unordered_map<std::string, ModelInstanceMaterial> materials_;
    std::vector<std::shared_ptr<nexus::assets::TextureAsset>> textures_;
};
