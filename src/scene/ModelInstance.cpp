#include "ModelInstance.h"

#include <functional>
#include <unordered_set>
#include <utility>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) *error = message;
}

} // namespace

std::unique_ptr<ModelInstance> ModelInstance::create(
    ModelInstanceCreateInfo create_info,
    std::string* error) {
    if (!create_info.model) {
        set_error(error, "ModelInstance requires a ModelAsset");
        return nullptr;
    }
    std::string validation_error;
    if (!create_info.model->validate(&validation_error)) {
        set_error(error, "ModelInstance received an invalid ModelAsset: " + validation_error);
        return nullptr;
    }

    auto instance = std::unique_ptr<ModelInstance>(new ModelInstance());
    instance->model_ref_ = create_info.model->handle;
    instance->name_ = create_info.model->name;
    instance->transform_ = create_info.transform;
    instance->root_node_ = create_info.model->root_node;
    instance->nodes_.reserve(create_info.model->nodes.size());

    for (const nexus::assets::ModelNode& source_node : create_info.model->nodes) {
        ModelInstanceNode node;
        node.name = source_node.name;
        node.parent_index = source_node.parent_index;
        node.children = source_node.children;
        node.local_transform = source_node.local_transform;
        node.source_node_path = source_node.source_node_path;
        node.meshes.reserve(source_node.mesh_refs.size());
        for (const AssetHandle& mesh_ref : source_node.mesh_refs) {
            const auto gpu_mesh = create_info.gpu_meshes.find(mesh_ref.uuid);
            if (gpu_mesh == create_info.gpu_meshes.end() || !gpu_mesh->second) {
                set_error(error,
                    "ModelInstance cannot resolve GpuMesh UUID '" + mesh_ref.uuid +
                    "' used by node '" + source_node.name + "'");
                return nullptr;
            }
            node.meshes.push_back({mesh_ref, gpu_mesh->second});
        }
        instance->nodes_.push_back(std::move(node));
    }

    for (const std::shared_ptr<nexus::assets::MaterialAsset>& material :
        create_info.materials) {
        if (material && material->handle.valid()) {
            ModelInstanceMaterial runtime_material{
                material->base_color,
                material->metallic,
                material->roughness,
                material->alpha_mode,
                material->alpha_cutoff,
                material->double_sided
            };
            if (const auto* binding = material->texture(
                    nexus::assets::MaterialTextureSemantic::BaseColor)) {
                runtime_material.base_color_texture_ref = binding->texture_ref;
            }
            instance->materials_[material->handle.uuid] =
                std::move(runtime_material);
        }
    }
    instance->textures_ = std::move(create_info.textures);
    instance->update_world_transforms();
    return instance;
}

void ModelInstance::update_world_transforms() {
    if (root_node_ >= nodes_.size()) return;
    const glm::mat4 instance_matrix = transform_.matrix();
    std::function<void(uint32_t, const glm::mat4&)> update =
        [&](uint32_t node_index, const glm::mat4& parent_world) {
            if (node_index >= nodes_.size()) return;
            ModelInstanceNode& node = nodes_[node_index];
            node.world_transform = parent_world * node.local_transform;
            for (uint32_t child_index : node.children) {
                update(child_index, node.world_transform);
            }
        };
    update(root_node_, instance_matrix);
}

const ModelInstanceMaterial& ModelInstance::material(
    const AssetHandle& material_ref) const {
    static const ModelInstanceMaterial default_material{};
    const auto found = materials_.find(material_ref.uuid);
    return found == materials_.end() ? default_material : found->second;
}
