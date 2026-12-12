#pragma once

#include "../../scene/PrefabData.h"
#include <nlohmann/json.hpp>

namespace sentwin::assets {

struct ModelPrefabVariantMaterial {
    scene::PrefabNodeId node;
    std::string slot;
    AssetHandle mesh;
    AssetHandle material;
};

struct ModelPrefabVariant {
    AssetHandle asset;
    AssetHandle base;
    std::string name;
    std::string base_generation;
    std::vector<ModelPrefabVariantMaterial> materials;
};

inline bool is_model_prefab_variant_document(const nlohmann::json& value) {
    return value.is_object() && value.contains("asset_type") && value["asset_type"] == "Prefab" &&
        value.contains("format_version") && value["format_version"].is_number_integer() && value["format_version"] == 2;
}

inline nlohmann::json model_prefab_variant_json(const ModelPrefabVariant& variant) {
    auto materials = nlohmann::json::array();
    for (const auto& item : variant.materials)
        materials.push_back({{"node_id", item.node.value}, {"slot_id", item.slot},
            {"mesh_uuid", item.mesh.uuid}, {"material_uuid", item.material.uuid}});
    return {{"asset_type", "Prefab"}, {"format_version", 2}, {"asset_uuid", variant.asset.uuid},
        {"base_prefab_uuid", variant.base.uuid}, {"base_generation", variant.base_generation},
        {"name", variant.name}, {"material_overrides", std::move(materials)}};
}

inline ModelPrefabVariant read_model_prefab_variant(const nlohmann::json& value) {
    if (!is_model_prefab_variant_document(value) || value.size() != 7)
        throw std::runtime_error("Invalid or unsupported Model Prefab Variant envelope");
    ModelPrefabVariant variant{{value.at("asset_uuid")}, {value.at("base_prefab_uuid")},
        value.at("name"), value.at("base_generation")};
    const auto valid = scene::EmbeddedModelMesh::valid_identity;
    if (!valid(variant.asset.uuid) || !valid(variant.base.uuid) || variant.asset == variant.base ||
        !valid(variant.base_generation) || variant.name.empty() || variant.name.size() > 1024)
        throw std::runtime_error("Invalid or cyclic Model Prefab Variant base identity");
    const auto& materials = value.at("material_overrides");
    if (!materials.is_array() || materials.size() > 65536)
        throw std::runtime_error("Invalid Model Prefab Variant override table");
    std::set<std::pair<std::string, std::string>> keys;
    for (const auto& item : materials) {
        if (!item.is_object() || item.size() != 4)
            throw std::runtime_error("Unsupported Model Prefab Variant override fields");
        ModelPrefabVariantMaterial override{{item.at("node_id")}, item.at("slot_id"),
            {item.at("mesh_uuid")}, {item.at("material_uuid")}};
        if (!valid(override.node.value) || !valid(override.slot) || !valid(override.mesh.uuid) ||
            !valid(override.material.uuid) || !keys.emplace(override.node.value, override.slot).second)
            throw std::runtime_error("Invalid or duplicate Model Prefab Variant material slot");
        variant.materials.push_back(std::move(override));
    }
    return variant;
}

} // namespace sentwin::assets
