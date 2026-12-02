#pragma once

#include "PrefabData.h"

#include <optional>
#include <unordered_map>

class Scene;

namespace sentwin::scene {

enum class PrefabDataBuildStatus : std::uint8_t {
    Success,
    TargetMissing,
    InvalidAssetUuid,
    InvalidSubtree,
    UnsupportedComponent,
    UnsupportedExternalReference,
    InvalidPrefab,
};

struct PrefabDataBuildResult {
    PrefabDataBuildStatus status = PrefabDataBuildStatus::InvalidPrefab;
    std::string diagnostic;
    std::optional<PrefabData> data;
    std::unordered_map<GameObjectId, PrefabNodeId> game_object_to_prefab_node;

    bool success() const noexcept {
        return status == PrefabDataBuildStatus::Success && data.has_value();
    }
};

class PrefabDataBuilder {
public:
    static PrefabDataBuildResult build(
        const Scene& scene,
        const GameObjectId& root_id,
        AssetHandle prefab_asset_uuid);
};

} // namespace sentwin::scene
