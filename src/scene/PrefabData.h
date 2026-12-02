#pragma once

#include "ComponentSnapshot.h"
#include "GameObjectId.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <memory>

namespace sentwin::scene {

inline constexpr std::uint32_t kPrefabDataVersion = 1;

// Local to one Prefab asset; never a Scene GameObjectId or a display path.
struct PrefabNodeId {
    std::string value;
    bool valid() const noexcept { return !value.empty(); }
    bool operator==(const PrefabNodeId&) const = default;
};

// A Behavior/Script GameObject-valued property is stored with an empty
// GameObjectId placeholder and resolved via this prefab-local target.
struct PrefabObjectReference {
    PrefabNodeId owner_node_id;
    ComponentType component_type = ComponentType::Unknown;
    std::string property_id;
    PrefabNodeId target_node_id;
};

struct PrefabNodeData {
    PrefabNodeId id;
    PrefabNodeId parent_id; // Empty only for the root.
    std::size_t sibling_index = 0;
    std::string name;
    bool active = true;
    std::vector<ComponentSnapshot> components;
    std::uint8_t layer = 0;
};

struct PrefabData {
    std::uint32_t version = kPrefabDataVersion;
    AssetHandle asset_uuid;
    PrefabNodeId root_node_id;
    std::vector<PrefabNodeData> nodes;
    std::vector<PrefabObjectReference> object_references;
};

// Scene-side identity, separate from the asset document. Not yet stored in
// .scene: integration of instance links is a later step.
struct PrefabInstanceNodeLink {
    PrefabNodeId prefab_node_id;
    GameObjectId game_object_id;
};

struct PrefabInstanceIdentity {
    AssetHandle prefab_asset_uuid;
    GameObjectId instance_root_id;
    std::vector<PrefabInstanceNodeLink> nodes;
};

struct PrefabInstanceLink {
    AssetHandle prefab_asset_uuid;
    PrefabNodeId prefab_node_id;
    GameObjectId instance_root_id;
    bool missing_prefab = false; // Runtime/editor state; not authoritative asset data.
    std::uint64_t source_generation = 1;
    std::shared_ptr<const PrefabData> source_prefab;
};

enum class PrefabDataStatus : std::uint8_t {
    Success, InvalidVersion, InvalidAssetUuid, InvalidNodeId,
    DuplicateNodeId, InvalidHierarchy, InvalidComponent,
    InvalidReference, InvalidInstance,
};

struct PrefabDataResult {
    PrefabDataStatus status = PrefabDataStatus::Success;
    std::string diagnostic;
    bool success() const noexcept { return status == PrefabDataStatus::Success; }
};

PrefabDataResult validate_prefab_data(const PrefabData& data);
PrefabDataResult validate_prefab_instance_identity(
    const PrefabData& data, const PrefabInstanceIdentity& identity);
std::size_t estimate_prefab_data_bytes(const PrefabData& data) noexcept;

} // namespace sentwin::scene
