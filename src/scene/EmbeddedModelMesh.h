#pragma once

#include "../assets/AssetHandle.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <map>
#include <string_view>
#include <set>
#include <vector>

namespace sentwin::scene {

struct EmbeddedModelSlot {
    AssetHandle mesh;
    std::string slot_id;
    uint32_t submesh_index = 0;
    AssetHandle material;
    bool operator==(const EmbeddedModelSlot&) const = default;
};

struct EmbeddedModelMesh {
    AssetHandle model;
    AssetHandle prefab;
    std::string generation;
    std::vector<EmbeddedModelSlot> slots;
    std::map<std::string, std::string, std::less<>> material_overrides;
    AssetHandle skeleton;
    std::string skin_owner;
    bool operator==(const EmbeddedModelMesh&) const = default;

    static bool valid_identity(std::string_view value) {
        return !value.empty() && value.size() <= 256 &&
            std::ranges::none_of(value, [](unsigned char ch) {
                return std::iscntrl(ch) || std::isspace(ch) || ch == '/' || ch == '\\';
            });
    }

    const EmbeddedModelSlot* find_slot(std::string_view id) const {
        const auto found = std::ranges::find(slots, id, &EmbeddedModelSlot::slot_id);
        return found == slots.end() ? nullptr : &*found;
    }

    bool valid() const {
        if (!valid_identity(model.uuid) || !valid_identity(prefab.uuid) || model == prefab ||
            !valid_identity(generation) || slots.empty() || material_overrides.size() > 65536) return false;
        if (skeleton.valid() != !skin_owner.empty() ||
            (skeleton.valid() && (!valid_identity(skeleton.uuid) || !valid_identity(skin_owner)))) return false;
        for (const auto& [slot, uuid] : material_overrides)
            if (!valid_identity(slot) || !valid_identity(uuid)) return false;
        std::set<std::string> identities;
        std::set<std::string> meshes;
        std::string previous;
        uint32_t expected = 0;
        for (const auto& slot : slots) {
            if (slot.mesh.uuid != previous) {
                if (!meshes.insert(slot.mesh.uuid).second) return false;
                previous = slot.mesh.uuid;
                expected = 0;
            }
            if (!valid_identity(slot.mesh.uuid) || !valid_identity(slot.slot_id) ||
                (!slot.material.uuid.empty() && !valid_identity(slot.material.uuid)) ||
                !identities.insert(slot.slot_id).second ||
                slot.submesh_index != expected++) return false;
        }
        return true;
    }
};

} // namespace sentwin::scene
