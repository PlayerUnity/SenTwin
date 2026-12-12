#pragma once

#include "EmbeddedModelMesh.h"
#include <nlohmann/json.hpp>

namespace sentwin::scene {

inline nlohmann::json embedded_model_mesh_json(const EmbeddedModelMesh& value) {
    auto slots = nlohmann::json::array();
    for (const auto& slot : value.slots)
        slots.push_back({{"mesh_uuid", slot.mesh.uuid}, {"slot_id", slot.slot_id},
            {"submesh_index", slot.submesh_index}, {"material_uuid", slot.material.uuid}});
    nlohmann::json result{{"model_uuid", value.model.uuid}, {"prefab_uuid", value.prefab.uuid},
        {"generation", value.generation}, {"slots", std::move(slots)}};
    if (!value.material_overrides.empty()) result["material_overrides"] = value.material_overrides;
    if (value.skeleton.valid()) {
        result["skeleton_uuid"] = value.skeleton.uuid;
        result["skin_owner_node_id"] = value.skin_owner;
    }
    return result;
}

inline EmbeddedModelMesh read_embedded_model_mesh(const nlohmann::json& value) {
    EmbeddedModelMesh mesh{{value.at("model_uuid")}, {value.at("prefab_uuid")}, value.at("generation")};
    for (const auto& slot : value.at("slots"))
        mesh.slots.push_back({{slot.at("mesh_uuid")}, slot.at("slot_id"),
            slot.at("submesh_index"), {slot.at("material_uuid")}});
    if (const auto overrides = value.find("material_overrides"); overrides != value.end()) {
        if (!overrides->is_object() || overrides->size() > 65536)
            throw std::runtime_error("Invalid embedded Model material overrides");
        overrides->get_to(mesh.material_overrides);
    }
    mesh.skeleton.uuid = value.value("skeleton_uuid", std::string{});
    mesh.skin_owner = value.value("skin_owner_node_id", std::string{});
    if (!mesh.valid()) throw std::runtime_error("Invalid embedded Model Mesh binding");
    return mesh;
}

} // namespace sentwin::scene
