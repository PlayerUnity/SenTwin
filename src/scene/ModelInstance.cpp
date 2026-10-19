#include "ModelInstance.h"
#include "../core/FrameDiagnostics.h"
#include "../core/Log.h"

#include <algorithm>
#include <functional>
#include <unordered_set>
#include <utility>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) *error = message;
}

bool matrix_equal(const glm::mat4& left, const glm::mat4& right) {
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row)
            if (left[column][row] != right[column][row]) return false;
    return true;
}

bool bounds_equal(const Aabb& left, const Aabb& right) {
    if (left.valid() != right.valid()) return false;
    if (!left.valid()) return true;
    return glm::all(glm::equal(left.min, right.min)) &&
           glm::all(glm::equal(left.max, right.max));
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
        node.cached_local_transform = source_node.local_transform;
        node.local_bounds = source_node.local_bounds;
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
                material->double_sided,
                material->use_vertex_colors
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
    instance->mark_resource_bindings_changed();
    instance->name_ = std::move(name);
    instance->game_object_id_ = {};
    instance->requested_parent_id_ = {};
    instance->requested_transform_is_local_ = false;
    instance->update_world_transforms();
    return instance;
}

bool ModelInstance::update_world_transforms() {
    nexus::core::diagnostics::Scope profile(nexus::core::diagnostics::Stage::TransformBounds);
    last_updated_nodes_.clear();
    if (root_node_ >= nodes_.size()) return false;
    const glm::mat4 instance_matrix = transform_.matrix();
    const bool instance_changed = !instance_transform_initialized_ ||
        !matrix_equal(instance_matrix, cached_instance_transform_);
    cached_instance_transform_ = instance_matrix;
    instance_transform_initialized_ = true;
    std::function<bool(uint32_t, const glm::mat4&, bool)> update =
        [&](uint32_t node_index,
            const glm::mat4& parent_world,
            bool parent_changed) -> bool {
            if (node_index >= nodes_.size()) return false;
            ModelInstanceNode& node = nodes_[node_index];
            nexus::core::diagnostics::count(nexus::core::diagnostics::Counter::ModelTransformVisit);
            const bool local_changed = !matrix_equal(
                node.local_transform, node.cached_local_transform);
            if (local_changed) {
                node.cached_local_transform = node.local_transform;
                ++node.transform_generation;
            }
            node.transform_dirty = false;
            const glm::mat4 world =
                parent_world * node.local_transform;
            const bool world_changed =
                node.world_transform_dirty || parent_changed ||
                local_changed ||
                !matrix_equal(node.world_transform, world);
            if (world_changed) {
                nexus::core::diagnostics::count(nexus::core::diagnostics::Counter::ModelWorldRecompute);
                node.world_transform = world;
                ++node.world_transform_generation;
                node.bounds_dirty = true;
            }
            node.world_transform_dirty = false;
            bool child_bounds_changed = false;
            if (world_changed) {
                for (uint32_t child_index : node.children) {
                    child_bounds_changed |= update(
                        child_index,
                        node.world_transform,
                        true);
                }
            }
            const Aabb previous_world = node.world_bounds;
            const Aabb previous_hierarchy =
                node.hierarchy_world_bounds;
            if (node.bounds_dirty || world_changed) {
                nexus::core::diagnostics::count(nexus::core::diagnostics::Counter::ModelBoundsRecompute);
                node.world_bounds = node.local_bounds.transformed(
                    node.world_transform);
            }
            if (node.bounds_dirty || world_changed ||
                child_bounds_changed) {
                node.hierarchy_world_bounds = node.world_bounds;
                for (uint32_t child_index : node.children) {
                    if (child_index < nodes_.size())
                        node.hierarchy_world_bounds.expand(
                            nodes_[child_index]
                                .hierarchy_world_bounds);
                }
            }
            const bool bounds_changed =
                !bounds_equal(previous_world, node.world_bounds) ||
                !bounds_equal(
                    previous_hierarchy,
                    node.hierarchy_world_bounds);
            if (bounds_changed) ++node.bounds_generation;
            node.bounds_dirty = false;
            if (local_changed || world_changed || bounds_changed)
                last_updated_nodes_.push_back(node_index);
            return local_changed || world_changed || bounds_changed;
        };
    bool changed = false;
    if (instance_changed) {
        changed = update(root_node_, instance_matrix, true);
    } else {
        std::vector<uint32_t> dirty_roots;
        dirty_roots.reserve(nodes_.size());
        for (uint32_t node_index = 0;
             node_index < nodes_.size();
             ++node_index) {
            ModelInstanceNode& node = nodes_[node_index];
            nexus::core::diagnostics::count(nexus::core::diagnostics::Counter::ModelTransformVisit);
            const bool dirty = node.transform_dirty ||
                node.world_transform_dirty || node.bounds_dirty ||
                !matrix_equal(
                    node.local_transform,
                    node.cached_local_transform);
            if (!dirty) continue;
            bool ancestor_dirty = false;
            uint32_t ancestor = node.parent_index;
            while (ancestor < nodes_.size()) {
                const ModelInstanceNode& parent = nodes_[ancestor];
                if (parent.transform_dirty ||
                    parent.world_transform_dirty ||
                    !matrix_equal(
                        parent.local_transform,
                        parent.cached_local_transform)) {
                    ancestor_dirty = true;
                    break;
                }
                ancestor = parent.parent_index;
            }
            if (!ancestor_dirty) dirty_roots.push_back(node_index);
        }
        for (uint32_t node_index : dirty_roots) {
            const uint32_t parent_index = nodes_[node_index].parent_index;
            const glm::mat4 parent_world =
                parent_index < nodes_.size()
                ? nodes_[parent_index].world_transform
                : instance_matrix;
            changed |= update(node_index, parent_world, false);

            uint32_t ancestor = parent_index;
            while (ancestor < nodes_.size()) {
                ModelInstanceNode& parent = nodes_[ancestor];
                const Aabb previous = parent.hierarchy_world_bounds;
                parent.hierarchy_world_bounds = parent.world_bounds;
                for (uint32_t child : parent.children) {
                    if (child < nodes_.size())
                        parent.hierarchy_world_bounds.expand(
                            nodes_[child].hierarchy_world_bounds);
                }
                if (!bounds_equal(
                        previous,
                        parent.hierarchy_world_bounds)) {
                    ++parent.bounds_generation;
                    changed = true;
                    last_updated_nodes_.push_back(ancestor);
                }
                ancestor = parent.parent_index;
            }
        }
    }
    std::sort(
        last_updated_nodes_.begin(),
        last_updated_nodes_.end());
    last_updated_nodes_.erase(
        std::unique(
            last_updated_nodes_.begin(),
            last_updated_nodes_.end()),
        last_updated_nodes_.end());
    if (changed) ++update_generation_;
    return changed;
}

const ModelInstanceMaterial& ModelInstance::material(
    const AssetHandle& material_ref) const {
    static const ModelInstanceMaterial default_material{};
    const auto found = materials_.find(material_ref.uuid);
    return found == materials_.end() ? default_material : found->second;
}

uint64_t ModelInstance::visibility_material_signature() const {
    namespace fd = nexus::core::diagnostics;
    if (visibility_material_version_ == resource_binding_version_) {
        fd::count(fd::Counter::VisibilityMaterialReuse);
        return visibility_material_signature_;
    }
    fd::count(fd::Counter::VisibilityMaterialRebuild);
    uint64_t signature = 1469598103934665603ull;
    const auto hash_combine = [](uint64_t& value, uint64_t part) {
        value ^= part + 0x9e3779b97f4a7c15ull + (value << 6) + (value >> 2);
    };
    std::vector<std::string> names;
    names.reserve(materials_.size());
    for (const auto& [name, material] : materials_) names.push_back(name);
    std::sort(names.begin(), names.end());
    for (const auto& name : names) {
        fd::count(fd::Counter::VisibilityMaterialVisit);
        hash_combine(signature, std::hash<std::string>{}(name));
        const auto& material = materials_.at(name);
        for (glm::length_t component = 0;
             component < material.base_color.length();
             ++component) {
            hash_combine(
                signature,
                std::hash<float>{}(
                    material.base_color[component]));
        }
        hash_combine(
            signature,
            std::hash<float>{}(material.metallic));
        hash_combine(
            signature,
            std::hash<float>{}(material.roughness));
        hash_combine(
            signature,
            std::hash<float>{}(
                material.alpha_cutoff));
        hash_combine(
            signature,
            static_cast<uint64_t>(
                material.alpha_mode));
        hash_combine(
            signature,
            material.double_sided ? 1 : 0);
        hash_combine(signature, material.use_vertex_colors ? 1 : 0);
        hash_combine(
            signature,
            material.packed_metallic_roughness
                ? 1 : 0);
        const std::array<AssetHandle, 6> textures{
            material.base_color_texture_ref,
            material.normal_texture_ref,
            material.metallic_texture_ref,
            material.roughness_texture_ref,
            material.occlusion_texture_ref,
            material.emissive_texture_ref,
        };
        for (const AssetHandle& texture : textures)
            hash_combine(
                signature,
                std::hash<std::string>{}(
                    texture.uuid));
        const std::array<ModelInstanceTextureUv, 6>
            texture_uvs{
                material.base_color_uv,
                material.normal_uv,
                material.metallic_uv,
                material.roughness_uv,
                material.occlusion_uv,
                material.emissive_uv,
            };
        for (const ModelInstanceTextureUv& uv :
             texture_uvs) {
            hash_combine(
                signature,
                uv.texcoord_set);
            for (glm::length_t column = 0;
                 column < uv.transform.length();
                 ++column) {
                for (glm::length_t row = 0;
                     row <
                         uv.transform[column].length();
                     ++row) {
                    hash_combine(
                        signature,
                        std::hash<float>{}(
                            uv.transform[column][row]));
                }
            }
        }
    }
    visibility_material_signature_ = signature;
    visibility_material_version_ = resource_binding_version_;
    return signature;
}
