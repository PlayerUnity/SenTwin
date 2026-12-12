#pragma once
#include "ComponentPropertyId.h"
#include "GameObjectSubtreeSnapshot.h"
#include "PrefabData.h"
#include <optional>

class Scene;
namespace sentwin::scene {
std::string prefab_component_override_id(ComponentPropertyId id);
struct PrefabOverrideEntry {
    PrefabNodeId node_id;
    std::string property_id;
    std::string display_name;
    std::string stable_slot_id;
    bool orphan = false;
    bool structural = false;
};
inline constexpr auto kPrefabPositionProperty = "transform.position";
inline constexpr auto kPrefabRotationProperty = "transform.rotation";
inline constexpr auto kPrefabScaleProperty = "transform.scale";
struct PrefabOverrideState {
    PrefabInstanceIdentity identity;
    std::shared_ptr<const PrefabData> baseline;
    std::uint64_t generation = 1;
    std::vector<PrefabOverrideEntry> entries;
};
std::optional<PrefabOverrideState> inspect_prefab_overrides(
    const Scene& scene, const GameObjectId& instance_root_id);
std::optional<GameObjectSubtreeSnapshot> build_revert_all_prefab_snapshot(
    const Scene& scene, const PrefabOverrideState& state, std::string* error = nullptr);
} // namespace sentwin::scene
