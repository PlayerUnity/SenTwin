#pragma once
#include "registry/AssetRegistryEntry.h"
#include <nlohmann/json.hpp>
#include <functional>
#include <stdexcept>
namespace sentwin::assets {
// Shared persistent UUID traversal; diagnostic source/baseline fields are not runtime roots.
inline void visit_asset_document_references(const nlohmann::json& value,
    const std::function<void(const std::string&, AssetType)>& visit, std::size_t depth = 0) {
        if (depth > 128) throw std::runtime_error("Reference document nesting exceeds limit.");
        if (value.is_array()) { for (const auto& child : value) visit_asset_document_references(child, visit, depth + 1); return; }
        if (!value.is_object()) return;
        for (auto it = value.begin(); it != value.end(); ++it) {
            const auto& key = it.key();
            AssetType type = AssetType::Unknown;
            if (key == "model_ref" || key == "model_uuid") type = AssetType::Model;
            else if (key == "mesh_ref" || key == "mesh_uuid") type = AssetType::Mesh;
            else if (key == "material_ref" || key == "material_uuid") type = AssetType::Material;
            else if (key == "texture_ref" || key == "texture_uuid") type = AssetType::Texture;
            else if (key == "font_uuid") type = AssetType::Font;
            else if (key == "environment_uuid") type = AssetType::Environment;
            else if (key == "input_action_uuid") type = AssetType::InputAction;
            else if (key == "script_asset_uuid") type = AssetType::CSharpScript;
            if (type != AssetType::Unknown) {
                visit(it->is_object() ? it->at("uuid").get<std::string>() : it->get<std::string>(), type);
            } else if (key == "prefab_instance") {
                visit(it->at("asset_uuid").get<std::string>(), AssetType::Prefab);
            } else if (key == "value" &&
                (value.value("value_type", std::string{}) == "asset_uuid" ||
                 value.value("type", std::string{}) == "asset_uuid")) {
                visit(it->get<std::string>(), AssetType::Unknown);
            } else if (key != "prefab_source" && key != "prefab_overrides" && it->is_structured()) {
                visit_asset_document_references(*it, visit, depth + 1);
            }
        }
}
}
