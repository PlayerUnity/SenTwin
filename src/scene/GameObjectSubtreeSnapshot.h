#pragma once

#include "ComponentSnapshot.h"
#include "GameObjectId.h"
#include "PrefabData.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

class Scene;

namespace sentwin::scene {

struct GameObjectSubtreeNodeSnapshot {
    GameObjectId id;
    GameObjectId parent_id;
    std::string name;
    bool active = true;
    std::vector<ComponentSnapshot> components;
    std::vector<GameObjectSubtreeNodeSnapshot> children;
    std::uint8_t layer = 0;
};

struct GameObjectSubtreeSnapshot {
    GameObjectId root_id;
    GameObjectId original_parent_id;
    std::size_t original_sibling_index = 0;
    GameObjectSubtreeNodeSnapshot root;
    PrefabInstanceLinks generated_prefab_links; // structural command history
};

using GameObjectIdRemap = std::unordered_map<GameObjectId, GameObjectId>;

struct ClonedGameObjectSubtreeSnapshot {
    GameObjectSubtreeSnapshot snapshot;
    GameObjectIdRemap source_to_duplicate;
};

struct SnapshotResult {
    bool success = false;
    std::string error;
    static SnapshotResult ok() { return {true, {}}; }
    static SnapshotResult failed(std::string message) {
        return {false, std::move(message)};
    }
};

std::optional<GameObjectSubtreeSnapshot> capture_subtree(
    const Scene& scene,
    const GameObjectId& root_id,
    std::string* error = nullptr);
std::optional<ClonedGameObjectSubtreeSnapshot> clone_subtree_snapshot(
    const GameObjectSubtreeSnapshot& source,
    std::string duplicate_root_name,
    std::string* error = nullptr);
std::optional<ClonedGameObjectSubtreeSnapshot> clone_subtree_snapshot(
    const Scene& scene,
    const GameObjectSubtreeSnapshot& source,
    std::string* error = nullptr);
SnapshotResult remap_internal_references(
    GameObjectSubtreeSnapshot& snapshot,
    const GameObjectIdRemap& source_to_duplicate);
SnapshotResult validate_cloned_snapshot(
    const GameObjectSubtreeSnapshot& source,
    const GameObjectSubtreeSnapshot& cloned,
    const GameObjectIdRemap& source_to_duplicate);
SnapshotResult restore_subtree(
    Scene& scene,
    const GameObjectSubtreeSnapshot& snapshot,
    const GameObjectId& parent_id,
    std::size_t sibling_index);
SnapshotResult validate_snapshot(const GameObjectSubtreeSnapshot& snapshot);
// Performs the common pre-restore validation in one pass: structural
// integrity first, then stable-ID collision checks against the active Scene.
SnapshotResult validate_snapshot_for_restore(
    const GameObjectSubtreeSnapshot& snapshot,
    const std::function<bool(const GameObjectId&)>& id_exists);
std::size_t estimate_memory_bytes(
    const GameObjectSubtreeSnapshot& snapshot) noexcept;

} // namespace sentwin::scene
