#pragma once

#include "PrefabAssetSerializer.h"
#include "../artifact/PersistentArtifactRegistry.h"
#include "../model/ModelPrefabData.h"

namespace sentwin::assets {

inline const scene::EmbeddedModelMesh* prefab_node_mesh(const scene::PrefabData& data, const scene::PrefabNodeId& id) {
    const auto node = std::ranges::find(data.nodes, id, &scene::PrefabNodeData::id);
    if (node == data.nodes.end()) return nullptr;
    for (const auto& item : node->components)
        if (const auto* mesh = std::get_if<scene::MeshRendererSnapshot>(&item); mesh && mesh->embedded_model)
            return &*mesh->embedded_model;
    return nullptr;
}

// One level of inheritance. Stable node/mesh/slot IDs carry the override
// across generations, while a removed node or slot blocks the projection.
inline bool project_model_prefab_variant(const ModelPrefabVariant& variant,
    const ModelContainerIndex& index, const std::string& generation,
    scene::PrefabData& output, std::string* error) {
    scene::PrefabData data;
    if (index.skeleton_ref.valid()) {
        if (error) *error = "Model Variants currently require a static base";
        return false;
    }
    if (index.prefab.uuid != variant.base.uuid ||
        !prepare_model_prefab_template(index, generation, variant.name, data, error)) return false;
    std::map<std::string_view, scene::EmbeddedModelMesh*> nodes;
    for (auto& node : data.nodes)
        for (auto& item : node.components)
            if (auto* mesh = std::get_if<scene::MeshRendererSnapshot>(&item); mesh && mesh->embedded_model)
                nodes.emplace(node.id.value, &*mesh->embedded_model);
    for (const auto& patch : variant.materials) {
        const auto node = nodes.find(patch.node.value);
        if (node != nodes.end()) {
            auto& slots = node->second->slots;
            const auto slot = std::ranges::find(slots, patch.slot, &scene::EmbeddedModelSlot::slot_id);
            if (slot != slots.end() && slot->mesh == patch.mesh) {
                slot->material = patch.material;
                continue;
            }
        }
        if (error) *error = "Variant override conflict: the base node or material slot was removed or changed: " + patch.node.value;
        return false;
    }
    data.asset_uuid = variant.asset;
    output = std::move(data);
    return true;
}

inline bool resolve_model_prefab_variant(const ModelPrefabVariant& variant,
    const PersistentArtifactRegistry& registry, const std::filesystem::path& artifacts,
    scene::PrefabData& output, std::string* error) {
    const auto* row = registry.find_model_prefab(variant.base.uuid);
    if (!row || registry.find_model_prefab(variant.asset.uuid)) {
        if (error) *error = "Variant base must be a published generated Model Prefab. Missing bases and Variant chains are unsupported.";
        return false;
    }
    ModelContainerIndex index;
    return registry.read_model_prefab(variant.base.uuid, artifacts, index, error) &&
        project_model_prefab_variant(variant, index, row->model_generation, output, error);
}

inline bool variant_directory_in_assets(const std::filesystem::path& directory, const std::filesystem::path& assets) {
    std::error_code error;
    const auto root = std::filesystem::canonical(assets, error);
    if (error) return false;
    auto current = std::filesystem::canonical(directory, error);
    if (error) return false;
    while (!current.empty()) {
        if (std::filesystem::equivalent(root, current, error)) return true;
        const auto parent = current.parent_path();
        if (parent == current) break;
        current = parent;
    }
    return false;
}

inline std::filesystem::path model_variant_path(const AssetRegistry& registry, const std::filesystem::path& assets,
    const AssetHandle& uuid) {
    const auto* row = registry.find_by_uuid(uuid.uuid);
    if (!row || row->missing || row->type != AssetType::Prefab || !row->validate()) return {};
    std::error_code error;
    const auto source = std::filesystem::canonical(assets / row->relative_path, error);
    if (error) return {};
    return variant_directory_in_assets(source.parent_path(), assets) ? source : std::filesystem::path{};
}

} // namespace sentwin::assets
