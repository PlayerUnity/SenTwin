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
    const sentwin::assets::MaterialTextureBinding& binding) {
    if (binding.texcoord_set > 1) {
        SENTWIN_WARN(
            "Material texture uuid='{}' requests UV{}; "
            "SenTwin currently supports UV0/UV1 and will use UV0",
            binding.texture_ref.uuid,
            binding.texcoord_set);
    }
    return {
        binding.texcoord_set <= 1
            ? binding.texcoord_set : 0u,
        binding.uv_transform};
}

} // namespace

ModelInstanceMaterial resolve_model_material(const sentwin::assets::MaterialAsset& source) {
    ModelInstanceMaterial runtime_material{
        source.base_color,
        source.metallic,
        source.roughness,
        source.alpha_mode,
        source.alpha_cutoff,
        source.double_sided,
        source.use_vertex_colors
    };
    runtime_material.emissive=source.emissive;
    runtime_material.normal_scale=source.normal_scale;
    runtime_material.occlusion_strength=source.occlusion_strength;
    if (const auto* binding = source.texture(
            sentwin::assets::MaterialTextureSemantic::BaseColor)) {
        runtime_material.base_color_texture_ref = binding->texture_ref;
        runtime_material.base_color_uv =
            runtime_texture_uv(*binding);
    }
    if (const auto* binding = source.texture(
            sentwin::assets::MaterialTextureSemantic::Normal)) {
        runtime_material.normal_texture_ref = binding->texture_ref;
        runtime_material.normal_uv =
            runtime_texture_uv(*binding);
    } else if (const auto* binding = source.texture(
            sentwin::assets::MaterialTextureSemantic::Height)) {
        runtime_material.normal_texture_ref = binding->texture_ref;
        runtime_material.normal_uv =
            runtime_texture_uv(*binding);
    }
    if (const auto* binding = source.texture(
            sentwin::assets::MaterialTextureSemantic::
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
        const auto* metallic = source.texture(
            sentwin::assets::MaterialTextureSemantic::Metallic);
        const auto* roughness = source.texture(
            sentwin::assets::MaterialTextureSemantic::Roughness);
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
    if (const auto* binding = source.texture(
            sentwin::assets::MaterialTextureSemantic::Occlusion)) {
        runtime_material.occlusion_texture_ref =
            binding->texture_ref;
        runtime_material.occlusion_uv =
            runtime_texture_uv(*binding);
    }
    if (const auto* binding = source.texture(
            sentwin::assets::MaterialTextureSemantic::Emissive)) {
        runtime_material.emissive_texture_ref =
            binding->texture_ref;
        runtime_material.emissive_uv =
            runtime_texture_uv(*binding);
    }

    return runtime_material;
}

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
    instance->artifact_content_hash_ = std::move(create_info.artifact_content_hash);
    instance->material_remaps_ = create_info.model->material_remaps;
    instance->source_materials_ = std::move(create_info.source_materials);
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

    for (const sentwin::assets::ModelNode& source_node : create_info.model->nodes) {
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
            const auto mesh = create_info.meshes.find(mesh_ref.uuid);
            if (mesh == create_info.meshes.end() || !mesh->second.metadata ||
                mesh->second.mesh_ref != mesh_ref || mesh->second.metadata->handle != mesh_ref) {
                set_error(error,
                    "ModelInstance cannot resolve Mesh metadata UUID '" + mesh_ref.uuid +
                    "' used by node '" + source_node.name + "'");
                return nullptr;
            }
            node.meshes.push_back(mesh->second);
        }
        instance->nodes_.push_back(std::move(node));
    }

    for (const std::shared_ptr<sentwin::assets::MaterialAsset>& material :
        create_info.materials) {
        if (material && material->handle.valid()) {
            auto runtime_material = resolve_model_material(*material);
            instance->materials_[material->handle.uuid] =
                std::move(runtime_material);
        }
    }
    // Build stable slots once, before UI or rendering consumes them. A missing
    // guard/ambiguous source is visible but not a writable slot.
    std::map<std::string,size_t> identities;
    for(uint32_t n=0;n<instance->nodes_.size();++n) {
        const auto& node=instance->nodes_[n];
        for(const auto& mesh:node.meshes) {
            for(uint32_t sub=0;sub<mesh.metadata->submeshes.size();++sub) {
                const auto& range=mesh.metadata->submeshes[sub];
                const auto source=instance->source_materials_.find(range.material_ref.uuid);
                ModelMaterialSlot slot;
                slot.node_path=node.source_node_path;slot.mesh_uuid=mesh.mesh_ref.uuid;
                slot.node_index=n;slot.submesh_index=sub;slot.source_material=range.material_ref;
                if(source!=instance->source_materials_.end()) {
                    slot.source_name=source->second.name;
                    slot.id=model_material_slot_id(instance->model_ref_.uuid,slot.node_path,slot.mesh_uuid,
                        mesh.content_version,range.first_index,range.index_count,range.base_vertex,
                        model_material_source_guard(source->second));
                }
                slot.bindable=!slot.id.empty();
                const size_t index=instance->material_slots_.size();
                if(slot.bindable) {
                    const auto [it,inserted]=identities.emplace(slot.id,index);
                    if(!inserted) {slot.bindable=false;instance->material_slots_[it->second].bindable=false;}
                }
                instance->material_slot_lookup_.emplace(std::make_tuple(n,slot.mesh_uuid,sub),index);
                instance->material_slots_.push_back(std::move(slot));
            }
        }
    }
    instance->textures_ = std::move(create_info.textures);
    std::unordered_set<std::string> missing_uv_warnings;
    for (const ModelInstanceNode& node : instance->nodes_) {
        for (const ModelInstanceMeshBinding& mesh_binding :
             node.meshes) {
            if (!mesh_binding.metadata ||
                mesh_binding.metadata->texcoord_set_count >= 2)
                continue;
            for (const auto& submesh :
                 mesh_binding.metadata->submeshes) {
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
                    mesh_binding.mesh_ref.uuid +
                    "|" + submesh.material_ref.uuid;
                if (needs_uv1 &&
                    missing_uv_warnings.insert(
                        warning_key).second) {
                    SENTWIN_WARN(
                        "Missing Material UV Set: mesh='{}' "
                        "material='{}' requests UV1 but the Mesh "
                        "does not provide it; UV0 fallback is used",
                        mesh_binding.metadata->name,
                        submesh.material_ref.uuid);
                }
            }
        }
    }
    std::vector<InitialCoverageChunk> initial_chunks;
    for (const auto& [mesh_uuid, binding] : create_info.meshes) {
        if (!binding.metadata) continue;
        const auto& chunks = binding.metadata->chunks;
        for (size_t chunk_index = 0;
             chunk_index < chunks.size();
             ++chunk_index) {
            initial_chunks.push_back({
                mesh_uuid,
                static_cast<uint32_t>(chunk_index),
                chunks[chunk_index].lowest_lod,
                true});
        }
    }
    instance->initial_coverage_.configure(initial_chunks);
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

void ModelInstance::adopt_prepared_pose(ModelInstance& prepared) noexcept {
    transform_ = prepared.transform_;
    cached_instance_transform_ = prepared.cached_instance_transform_;
    instance_transform_initialized_ = prepared.instance_transform_initialized_;
    nodes_.swap(prepared.nodes_);
    last_updated_nodes_.swap(prepared.last_updated_nodes_);
    update_generation_ = prepared.update_generation_;
}

std::unique_ptr<ModelInstance> ModelInstance::clone_for_owner(std::string name,
    const GameObjectId& owner, const GameObjectId& parent) const {
    auto instance = clone(std::move(name));
    instance->game_object_id_ = owner;
    instance->requested_parent_id_ = parent;
    return instance;
}

bool ModelInstance::update_world_transforms() {
    sentwin::core::diagnostics::Scope profile(sentwin::core::diagnostics::Stage::TransformBounds);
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
            sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::ModelTransformVisit);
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
                sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::ModelWorldRecompute);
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
                sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::ModelBoundsRecompute);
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
            sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::ModelTransformVisit);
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
    static const ModelInstanceMaterial missing_material=[] {ModelInstanceMaterial m;m.base_color={1,0,1,1};m.roughness=1;return m;}();
    const auto found = materials_.find(material_ref.uuid);
    return found == materials_.end() ? (material_ref.valid()?missing_material:default_material) : found->second;
}

bool ModelInstance::publish_material(const std::string& uuid,const sentwin::assets::MaterialAsset& source) {
    bool changed=false;
    for(auto& [slot,value]:materials_) {
        const auto object=object_material_overrides_.find(slot);
        if(object!=object_material_overrides_.end()) {
            if(object->second==uuid) {
                const auto resolved=resolve_model_material(source);
                if(value!=resolved){value=resolved;changed=true;}
            }
            continue;
        }
        const auto remap=material_remaps_.find(slot);
        if((remap==material_remaps_.end()?slot:remap->second)!=uuid)continue;
        const auto resolved=resolve_model_material(source);
        if(value!=resolved){value=resolved;changed=true;}
    }
    if(changed)++material_generation_;
    return changed;
}

const ModelMaterialSlot* ModelInstance::material_slot(const std::string& id) const {
    if(id.empty())return nullptr;
    for(const auto& slot:material_slots_)if(slot.bindable&&slot.id==id)return &slot;
    return nullptr;
}

const sentwin::assets::MaterialAsset* ModelInstance::source_material(const std::string& id) const {
    const auto* slot=material_slot(id);if(!slot)return nullptr;
    const auto found=source_materials_.find(slot->source_material.uuid);
    return found==source_materials_.end()?nullptr:&found->second;
}

bool ModelInstance::set_material_overrides(const ModelMaterialOverrides& values) {
    if(object_material_overrides_==values)return false;
    for(const auto& [id,uuid]:object_material_overrides_)materials_.erase(id);
    object_material_overrides_=values;
    for(const auto& [id,uuid]:values)if(material_slot(id))materials_[id]=ModelInstanceMaterial{};
    ++material_generation_;
    return true;
}

const ModelInstanceMaterial& ModelInstance::material(uint32_t node,const std::string& mesh,uint32_t submesh,
    const AssetHandle& fallback) const {
    const auto it=material_slot_lookup_.find(std::tuple{node,std::string_view(mesh),submesh});
    if(it!=material_slot_lookup_.end()) {
        const auto& slot=material_slots_[it->second];
        if(slot.bindable&&object_material_overrides_.contains(slot.id)) {
            const auto resolved=materials_.find(slot.id);
            if(resolved!=materials_.end())return resolved->second;
        }
    }
    return material(fallback);
}

void append_model_material_texture_references(const ModelInstanceMaterial& m,
    std::vector<ModelRuntimeResourceKey>& resources) {
    const AssetHandle* textures[]{&m.base_color_texture_ref,&m.normal_texture_ref,&m.metallic_texture_ref,
        &m.roughness_texture_ref,&m.occlusion_texture_ref,&m.emissive_texture_ref};
    for (const auto* texture : textures)
        if (texture->valid()) resources.push_back({ModelRuntimeResourceType::Texture, texture->uuid});
}

void ModelInstance::append_material_texture_references(std::vector<ModelRuntimeResourceKey>& resources) const {
    for (const auto& [id, material] : materials_)
        append_model_material_texture_references(material, resources);
}

const std::string& ModelInstance::material_source_uuid(uint32_t node,const std::string& mesh,uint32_t submesh,
    const AssetHandle& fallback) const {
    const auto it=material_slot_lookup_.find(std::tuple{node,std::string_view(mesh),submesh});
    if(it!=material_slot_lookup_.end()) {
        const auto& slot=material_slots_[it->second];
        const auto value=object_material_overrides_.find(slot.id);
        if(slot.bindable&&value!=object_material_overrides_.end())return value->second;
    }
    return material_source_uuid(fallback);
}

uint64_t ModelInstance::visibility_material_signature() const {
    namespace fd = sentwin::core::diagnostics;
    if (visibility_material_version_ == resource_binding_version_ && visibility_material_generation_==material_generation_) {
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
        for(float value:{material.emissive.r,material.emissive.g,material.emissive.b})hash_combine(signature,std::hash<float>{}(value));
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
    visibility_material_generation_=material_generation_;
    return signature;
}
