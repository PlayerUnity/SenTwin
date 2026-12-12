#pragma once

#include "PrefabData.h"
#include "GameObjectSubtreeSnapshot.h"

#include <optional>
#include <unordered_map>

namespace sentwin::scene {

struct PreparedPrefabInstance {
    GameObjectSubtreeSnapshot snapshot;
    PrefabInstanceIdentity identity;
    PrefabData source_prefab;
    std::uint64_t source_generation = 1;
};

class PrefabInstantiationService {
public:
    static std::optional<PreparedPrefabInstance> prepare(
        const PrefabData& prefab, const GameObjectId& parent_id,
        std::size_t sibling_index, const std::optional<Transform>& root_transform,
        std::string* error = nullptr, const GameObjectId& existing_root = {});
};

} // namespace sentwin::scene
