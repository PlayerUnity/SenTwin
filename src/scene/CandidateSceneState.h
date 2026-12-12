#pragma once

#include "GameObjectContainer.h"
#include "SceneAuthoringSnapshot.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace sentwin::scene {

enum class CandidateAssetType : std::uint8_t {
    Mesh,
    Material,
    Model,
};

enum class CandidateAssetBindingState : std::uint8_t {
    Empty,
    Unresolved,
    Resolved,
    Missing,
};

struct CandidateAssetBinding {
    GameObjectId game_object_id;
    ComponentType component_type = ComponentType::Unknown;
    CandidateAssetType asset_type = CandidateAssetType::Mesh;
    std::uint32_t slot_index = 0;
    std::string uuid;
    CandidateAssetBindingState state =
        CandidateAssetBindingState::Unresolved;
};

using CandidateAssetResolver = std::function<bool(
    CandidateAssetType type, const std::string& uuid)>;

// An unpublished, CPU-only object graph built from persistent snapshot data.
// It deliberately contains no Scene owner, ModelInstance, Asset object, job,
// upload ticket, GPU object, cache address, or Vulkan handle.
struct CandidateSceneState {
    std::uint32_t snapshot_version = 0;
    GameObjectContainer game_objects;
    SceneAuthoringConfiguration configuration;
    std::vector<CandidateAssetBinding> asset_bindings;
    PrefabInstanceLinks prefab_links;
};

enum class CandidateSceneStateStatus : std::uint8_t {
    Success,
    InvalidSnapshot,
    InvalidResourceUuid,
    ComponentBuildFailed,
    HierarchyBuildFailed,
    InternalError,
};

struct CandidateSceneStateResult {
    CandidateSceneStateStatus status = CandidateSceneStateStatus::Success;
    std::string diagnostic;

    bool success() const noexcept {
        return status == CandidateSceneStateStatus::Success;
    }
};

CandidateSceneStateResult build_candidate_scene_state(
    const SceneAuthoringSnapshot& snapshot,
    CandidateSceneState& candidate,
    const CandidateAssetResolver& resolver = {});

} // namespace sentwin::scene
