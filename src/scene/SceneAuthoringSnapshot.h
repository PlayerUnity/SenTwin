#pragma once

#include "ComponentSnapshot.h"
#include "GameObjectId.h"
#include "PrefabData.h"
#include "ViewDisplaySettings.h"

#include <nlohmann/json_fwd.hpp>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class Scene;

namespace sentwin::scene {

inline constexpr std::uint32_t kSceneAuthoringSnapshotVersion = 1;

struct SceneAuthoringGameObjectSnapshot {
    GameObjectId id;
    GameObjectId parent_id;
    std::size_t sibling_index = 0;
    std::string name;
    bool active = true;
    std::vector<ComponentSnapshot> components;
    std::uint8_t layer = 0;
};

struct SceneAuthoringConfiguration {
    ViewDisplaySettings display_settings;
    GameObjectId active_camera_id;
    GameObjectId directional_light_id;
};

// Pure persistent Scene data. Editor Selection, command history, revisions,
// runtime instances, jobs, caches, GPU objects, and Vulkan handles do not
// belong here.
struct SceneAuthoringSnapshot {
    std::uint32_t version = kSceneAuthoringSnapshotVersion;
    SceneAuthoringConfiguration configuration;
    std::vector<SceneAuthoringGameObjectSnapshot> game_objects;
    PrefabInstanceLinks prefab_links;
};

enum class SceneAuthoringSnapshotStatus : std::uint8_t {
    Success,
    InvalidVersion,
    InvalidStableId,
    DuplicateStableId,
    ParentMissing,
    InvalidHierarchy,
    InvalidComponent,
    UnsupportedComponent,
    InternalError,
};

struct SceneAuthoringSnapshotResult {
    SceneAuthoringSnapshotStatus status =
        SceneAuthoringSnapshotStatus::Success;
    std::string diagnostic;

    bool success() const noexcept {
        return status == SceneAuthoringSnapshotStatus::Success;
    }
};

// CPU-only persistent decoder shared with Scene's component loader. No Scene,
// resource requests, runtime services or global asset state are touched.
SceneAuthoringSnapshotResult parse_component_scene_snapshot(
    const nlohmann::json&, SceneAuthoringSnapshot& output);
SceneAuthoringSnapshotResult capture_authoring_snapshot(
    const Scene& scene,
    SceneAuthoringSnapshot& snapshot);
SceneAuthoringSnapshotResult validate_authoring_snapshot(
    const SceneAuthoringSnapshot& snapshot);
std::size_t estimate_snapshot_bytes(
    const SceneAuthoringSnapshot& snapshot) noexcept;

} // namespace sentwin::scene
