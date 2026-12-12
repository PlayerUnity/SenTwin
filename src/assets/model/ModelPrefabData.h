#pragma once

#include "../artifact/ModelContainerArtifact.h"
#include "../../scene/PrefabData.h"

namespace sentwin::assets {

struct ModelPrefabGeometryRange {
    AssetHandle mesh;
    SubMesh range;
    std::string slot_id;
    AssetHandle default_material;
    bool skinned = false;
};

struct ModelPrefabMeshRenderer {
    scene::PrefabNodeId owner;
    std::vector<ModelPrefabGeometryRange> ranges;
};

struct ModelPrefabData {
    scene::PrefabData prefab;
    std::vector<ModelPrefabMeshRenderer> mesh_renderers;
};

// The container index is the persisted representation. Node transforms,
// mesh references and material ranges are shared with the legacy model reader.
inline bool decode_model_prefab_data(
    const ModelContainerIndex& index, ModelPrefabData& output, std::string* error) {
    output = {};
    if (index.prefab.uuid.empty()) {
        if (error) *error = index.prefab.diagnostic.empty()
            ? "Model has no generated Prefab template" : index.prefab.diagnostic;
        return false;
    }
    const auto& payload = index.header.payload;
    if (!index.validate(payload.offset + payload.size, error)) return false;
    ModelPrefabData candidate;
    auto& prefab = candidate.prefab;
    prefab.asset_uuid.uuid = index.prefab.uuid;
    prefab.root_node_id.value = index.prefab.node_ids[index.root_node];
    prefab.nodes.reserve(index.nodes.size());
    std::vector<size_t> sibling_counts(index.nodes.size(), 0);
    for (size_t i = 0; i < index.nodes.size(); ++i) {
        const auto& source = index.nodes[i];
        auto& node = prefab.nodes.emplace_back();
        node.id.value = index.prefab.node_ids[i];
        node.name = source.name;
        if (source.parent_index != kInvalidModelNodeIndex) {
            node.parent_id.value = index.prefab.node_ids[source.parent_index];
            node.sibling_index = sibling_counts[source.parent_index]++;
        }
        scene::TransformSnapshot transform;
        auto& local = transform.local;
        if (!model_prefab_local_transform(source.local_transform, local.position,
                local.rotation, local.scale)) return false;
        node.components.emplace_back(transform);
        if (source.mesh_indices.empty()) continue;

        auto& renderer = candidate.mesh_renderers.emplace_back();
        renderer.owner = node.id;
        for (const auto mesh_index : source.mesh_indices) {
            const auto& mesh = index.meshes[mesh_index];
            for (size_t j = 0; j < mesh.submeshes.size(); ++j) {
                const auto& range = mesh.submeshes[j];
                const auto remap = index.material_remaps.find(range.material_ref.uuid);
                const auto material = remap != index.material_remaps.end() && !remap->second.empty()
                    ? AssetHandle{remap->second}
                    : index.use_imported_materials ? range.material_ref : AssetHandle{};
                renderer.ranges.push_back({mesh.mesh_ref, range,
                    index.prefab.mesh_slots[mesh_index][j], material, mesh.skinned});
            }
        }
        // The standard snapshot records the renderer component. The model
        // template's range table is authoritative for all its draw bindings.
        const auto& first = renderer.ranges.front();
        scene::MeshRendererSnapshot snapshot;
        snapshot.mesh_ref = first.mesh;
        snapshot.material_ref = first.default_material;
        node.components.emplace_back(std::move(snapshot));
    }
    output = std::move(candidate);
    return true;
}

// Scene placement is independent of every source-local transform, including
// the source root, which may itself carry geometry or a nonidentity pivot.
inline bool prepare_model_prefab_template(const ModelContainerIndex& index,
    const std::string& generation, const std::string& name, scene::PrefabData& output,
    std::string* error) {
    ModelPrefabData decoded;
    if (generation.empty() || !decode_model_prefab_data(index, decoded, error)) return false;
    auto& prefab = decoded.prefab;
    const scene::PrefabNodeId placement_id{"placement-" + prefab.asset_uuid.uuid};
    std::map<std::string, const ModelPrefabMeshRenderer*> renderers;
    for (const auto& renderer : decoded.mesh_renderers) renderers.emplace(renderer.owner.value, &renderer);
    for (auto& node : prefab.nodes) {
        if (node.id == placement_id) {
            if (error) *error = "Embedded Model Prefab placement ID collides with a source node";
            return false;
        }
        if (node.id == prefab.root_node_id) node.parent_id = placement_id;
        if (const auto renderer = renderers.find(node.id.value); renderer != renderers.end()) {
            scene::EmbeddedModelMesh binding{index.model_ref, prefab.asset_uuid, generation};
            std::map<std::string, uint32_t> range_indices;
            for (const auto& range : renderer->second->ranges)
                binding.slots.push_back({range.mesh, range.slot_id, range_indices[range.mesh.uuid]++,
                    range.default_material});
            if (std::ranges::any_of(renderer->second->ranges, &ModelPrefabGeometryRange::skinned)) {
                binding.skeleton = index.skeleton_ref;
                binding.skin_owner = node.id.value;
            }
            auto& snapshot = std::get<scene::MeshRendererSnapshot>(node.components.back());
            snapshot.mesh_ref = {};
            snapshot.material_ref = {};
            snapshot.embedded_model = std::move(binding);
        }
    }
    prefab.root_node_id = placement_id;
    prefab.nodes.insert(prefab.nodes.begin(), {placement_id, {}, 0, name, true,
        {scene::TransformSnapshot{}}});
    output = std::move(prefab);
    return true;
}

} // namespace sentwin::assets
