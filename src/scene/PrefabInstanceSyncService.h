#pragma once

#include "PrefabData.h"

#include <cstdint>
#include <string>
#include <vector>

class Scene;

namespace sentwin::scene {
enum class PrefabSyncStatus : std::uint8_t {
    Success, NoChange, AssetMissing, AsyncResultExpired, StructuralConflict, InvalidData
};
struct PrefabSyncConflict { GameObjectId instance_root_id; PrefabNodeId node_id; std::string diagnostic; };
struct PrefabSyncResult {
    PrefabSyncStatus status = PrefabSyncStatus::NoChange;
    std::size_t instances_updated = 0;
    std::size_t fields_updated = 0;
    std::vector<PrefabSyncConflict> conflicts;
    bool success() const { return status == PrefabSyncStatus::Success || status == PrefabSyncStatus::NoChange; }
};

class PrefabInstanceSyncService {
public:
    static PrefabSyncResult synchronize(Scene& scene, const PrefabData& updated,
        std::uint64_t generation);
};
} // namespace sentwin::scene
