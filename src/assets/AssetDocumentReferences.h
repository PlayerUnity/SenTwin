#pragma once
#include "registry/AssetRegistryEntry.h"
#include "../scene/EmbeddedModelMeshJson.h"
#include "../scene/ModelAnimationPlaybackJson.h"
#include <nlohmann/json.hpp>
#include <functional>
#include <stdexcept>
namespace sentwin::assets {
using EmbeddedModelReferenceVisitor = std::function<void(const scene::EmbeddedModelMesh&)>;

// Shared persistent UUID traversal; diagnostic source/baseline fields are not runtime roots.
inline void visit_asset_document_references(const nlohmann::json& value,
    const std::function<void(const std::string&, AssetType)>& visit,
    const EmbeddedModelReferenceVisitor& embedded = {}, std::size_t depth = 0, bool nested_fallback = false) {
        if (depth > 128) throw std::runtime_error("Reference document nesting exceeds limit.");
    if (value.is_array()) { for (const auto& child : value) visit_asset_document_references(child, visit, embedded, depth + 1, nested_fallback); return; }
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
            } else if (key == "model_animation") {
                visit(scene::read_model_animation_playback(*it).clip.uuid, AssetType::Animation);
            } else if (key == "embedded_model") {
                const auto binding = scene::read_embedded_model_mesh(*it);
                if (embedded && !nested_fallback) embedded(binding);
                visit(binding.model.uuid, AssetType::Model);
                if (binding.skeleton.valid()) visit(binding.skeleton.uuid, AssetType::Skeleton);
                if (!nested_fallback)
                    for (const auto& slot : binding.slots) visit(slot.material.uuid, AssetType::Material);
                for (const auto& [slot, uuid] : binding.material_overrides) visit(uuid, AssetType::Material);
            } else if (key == "prefab_source") {
                // Verify generated baseline identity even if the Scene suppressed
                // every renderer. Saved baseline materials are not runtime roots.
                if (!embedded || !it->contains("nodes")) continue;
                const auto& root = it->at("root_node_id").get<std::string>();
                if (!root.starts_with("placement-")) continue;
                for (const auto& node : it->at("nodes")) {
                    for (const auto& component : node.at("components")) {
                        if (!component.contains("embedded_model")) continue;
                        const auto binding = scene::read_embedded_model_mesh(component.at("embedded_model"));
                        if (root != "placement-" + binding.prefab.uuid)
                            throw std::runtime_error("Generated model baseline has the wrong base Prefab UUID.");
                        embedded(binding);
                        visit(binding.model.uuid, AssetType::Model);
                    }
                }
            } else if (key == "value" &&
                (value.value("value_type", std::string{}) == "asset_uuid" ||
                 value.value("type", std::string{}) == "asset_uuid")) {
                visit(it->get<std::string>(), AssetType::Unknown);
            } else if (key != "prefab_overrides" && it->is_structured()) {
                visit_asset_document_references(*it, visit, embedded, depth + 1, nested_fallback);
            }
        }
}
}
