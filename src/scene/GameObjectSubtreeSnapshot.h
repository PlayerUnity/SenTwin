#pragma once

#include "GameObjectId.h"
#include "Material.h"
#include "Transform.h"
#include "../assets/AssetHandle.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

class Scene;

namespace nexus::scene {

struct TransformSnapshot { Transform local; };
struct MeshRendererSnapshot {
    AssetHandle mesh_ref;
    AssetHandle material_ref;
    Material material;
};
struct ModelSnapshot { AssetHandle model_ref; };
struct CameraSnapshot {
    float field_of_view_degrees = 45.0f;
    float near_plane = 0.1f;
    float far_plane = 10000.0f;
};
struct DirectionalLightSnapshot {
    glm::vec3 color{1.0f, 0.96f, 0.84f};
    float intensity = 1.0f;
};

using ComponentSnapshot = std::variant<
    TransformSnapshot,
    MeshRendererSnapshot,
    ModelSnapshot,
    CameraSnapshot,
    DirectionalLightSnapshot>;

struct GameObjectSubtreeNodeSnapshot {
    GameObjectId id;
    GameObjectId parent_id;
    std::string name;
    bool active = true;
    std::vector<ComponentSnapshot> components;
    std::vector<GameObjectSubtreeNodeSnapshot> children;
};

struct GameObjectSubtreeSnapshot {
    GameObjectId root_id;
    GameObjectId original_parent_id;
    std::size_t original_sibling_index = 0;
    GameObjectSubtreeNodeSnapshot root;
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

} // namespace nexus::scene
