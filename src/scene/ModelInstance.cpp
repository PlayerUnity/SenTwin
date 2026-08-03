#include "ModelInstance.h"
#include "../core/Log.h"

#include <algorithm>
#include <functional>
#include <unordered_set>
#include <utility>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) *error = message;
}

ModelInstanceTextureUv runtime_texture_uv(
    const nexus::assets::MaterialTextureBinding& binding) {
    if (binding.texcoord_set > 1) {
        NEXUS_WARN(
            "Material texture uuid='{}' requests UV{}; "
            "Nexus currently supports UV0/UV1 and will use UV0",
            binding.texture_ref.uuid,
            binding.texcoord_set);
    }
    return {
        binding.texcoord_set <= 1
            ? binding.texcoord_set : 0u,
        binding.uv_transform};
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
    instance->active_ = create_info.active;
    instance->game_object_id_ = std::move(
        create_info.game_object_id);
    instance->requested_parent_id_ = std::move(
        create_info.parent_id);
    instance->requested_transform_is_local_ =
        create_info.transform_is_local;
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
                runtime_material.base_color_uv =
                    runtime_texture_uv(*binding);
            }
            if (const auto* binding = material->texture(
                    nexus::assets::MaterialTextureSemantic::Normal)) {
                runtime_material.normal_texture_ref = binding->texture_ref;
                runtime_material.normal_uv =
                    runtime_texture_uv(*binding);
            } else if (const auto* binding = material->texture(
                    nexus::assets::MaterialTextureSemantic::Height)) {
                runtime_material.normal_texture_ref = binding->texture_ref;
                runtime_material.normal_uv =
                    runtime_texture_uv(*binding);
            }
            if (const auto* binding = material->texture(
                    nexus::assets::MaterialTextureSemantic::
                        MetallicRoughness)) {
                runtime_material.metallic_texture_ref =
                    binding->texture_ref;
                runtime_material.roughness_texture_ref =
                    binding->texture_ref;
                runtime_material.metallic_uv =
                    runtime_texture_uv(*binding);
                runtime_material.roughness_uv =
                    runtime_texture_uv(*binding);
                runtime_material.packed_metallic_roughness = true;
            } else {
                const auto* metallic = material->texture(
                    nexus::assets::MaterialTextureSemantic::Metallic);
                const auto* roughness = material->texture(
                    nexus::assets::MaterialTextureSemantic::Roughness);
                if (metallic)
                    runtime_material.metallic_texture_ref =
                        metallic->texture_ref;
                if (metallic)
                    runtime_material.metallic_uv =
                        runtime_texture_uv(*metallic);
                if (roughness)
                    runtime_material.roughness_texture_ref =
                        roughness->texture_ref;
                if (roughness)
                    runtime_material.roughness_uv =
                        runtime_texture_uv(*roughness);
            }
            if (const auto* binding = material->texture(
                    nexus::assets::MaterialTextureSemantic::Occlusion)) {
                runtime_material.occlusion_texture_ref =
                    binding->texture_ref;
                runtime_material.occlusion_uv =
                    runtime_texture_uv(*binding);
            }
            if (const auto* binding = material->texture(
                    nexus::assets::MaterialTextureSemantic::Emissive)) {
                runtime_material.emissive_texture_ref =
                    binding->texture_ref;
                runtime_material.emissive_uv =
                    runtime_texture_uv(*binding);
            }
            instance->materials_[material->handle.uuid] =
                std::move(runtime_material);
        }
    }
    instance->textures_ = std::move(create_info.textures);
    std::unordered_set<std::string> missing_uv_warnings;
    for (const ModelInstanceNode& node : instance->nodes_) {
        for (const ModelInstanceMeshBinding& mesh_binding :
             node.meshes) {
            if (!mesh_binding.gpu_mesh ||
                mesh_binding.gpu_mesh->texcoord_set_count() >= 2)
                continue;
            for (const auto& submesh :
                 mesh_binding.gpu_mesh->submeshes()) {
                const auto found = instance->materials_.find(
                    submesh.material_ref.uuid);
                if (found == instance->materials_.end())
                    continue;
                const ModelInstanceMaterial& material =
                    found->second;
                const bool needs_uv1 =
                    (material.base_color_texture_ref.valid() &&
                     material.base_color_uv.texcoord_set == 1) ||
                    (material.normal_texture_ref.valid() &&
                     material.normal_uv.texcoord_set == 1) ||
                    (material.metallic_texture_ref.valid() &&
                     material.metallic_uv.texcoord_set == 1) ||
                    (material.roughness_texture_ref.valid() &&
                     material.roughness_uv.texcoord_set == 1) ||
                    (material.occlusion_texture_ref.valid() &&
                     material.occlusion_uv.texcoord_set == 1) ||
                    (material.emissive_texture_ref.valid() &&
                     material.emissive_uv.texcoord_set == 1);
                const std::string warning_key =
                    mesh_binding.gpu_mesh->source_handle().uuid +
                    "|" + submesh.material_ref.uuid;
                if (needs_uv1 &&
                    missing_uv_warnings.insert(
                        warning_key).second) {
                    NEXUS_WARN(
                        "Missing Material UV Set: mesh='{}' "
                        "material='{}' requests UV1 but the Mesh "
                        "does not provide it; UV0 fallback is used",
                        mesh_binding.gpu_mesh->name(),
                        submesh.material_ref.uuid);
                }
            }
        }
    }
    std::vector<InitialCoverageChunk> initial_chunks;
    for (const auto& [mesh_uuid, gpu_mesh] :
         create_info.gpu_meshes) {
        if (!gpu_mesh) continue;
        const auto& chunks = gpu_mesh->chunks();
        for (size_t chunk_index = 0;
             chunk_index < chunks.size();
             ++chunk_index) {
            uint32_t lowest_lod = 0;
            for (const auto& lod : chunks[chunk_index].lods)
                lowest_lod = std::max(lowest_lod, lod.level);
            initial_chunks.push_back({
                mesh_uuid,
                static_cast<uint32_t>(chunk_index),
                lowest_lod,
                true});
        }
    }
    instance->initial_coverage_.configure(initial_chunks);
    for (const auto& [mesh_uuid, gpu_mesh] :
         create_info.gpu_meshes) {
        if (!gpu_mesh) continue;
        for (size_t chunk_index = 0;
             chunk_index < gpu_mesh->chunks().size();
             ++chunk_index) {
            if (!gpu_mesh->chunk_resident(chunk_index)) continue;
            const auto& chunk = gpu_mesh->chunks()[chunk_index];
            uint32_t lowest_lod = 0;
            for (const auto& lod : chunk.lods)
                lowest_lod = std::max(lowest_lod, lod.level);
            instance->initial_coverage_.mark_resident(
                mesh_uuid,
                static_cast<uint32_t>(chunk_index),
                instance->initial_coverage_.mode() ==
                        InitialCoverageMode::CompleteLod0
                    ? 0u : lowest_lod);
        }
    }
    instance->update_world_transforms();
    return instance;
}

std::unique_ptr<ModelInstance> ModelInstance::clone(std::string name) const {
    auto instance = std::unique_ptr<ModelInstance>(new ModelInstance(*this));
    instance->name_ = std::move(name);
    instance->game_object_id_ = {};
    instance->requested_parent_id_ = {};
    instance->requested_transform_is_local_ = false;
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
