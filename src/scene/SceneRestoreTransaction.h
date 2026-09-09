#pragma once

#include "CandidateSceneState.h"
#include "../editor/PlayModeIdentity.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

class Scene;

namespace nexus::scene {

enum class SceneRestorePhase : std::uint8_t {
    Idle,
    Prepared,
    Committed,
    Finalized,
    RolledBack,
    Failed,
};

enum class SceneRestoreStatus : std::uint8_t {
    Success,
    InvalidPhase,
    InvalidSnapshot,
    CandidateBuildFailed,
    CommitFailed,
    IdentityMismatch,
    InternalError,
};

struct SceneRestoreNotification {
    nexus::editor::SceneIdentity scene_identity;
    nexus::editor::RuntimeEpoch runtime_epoch;
    nexus::editor::RenderGeneration render_generation;
    std::uint64_t transform_generation = 0;
    std::uint64_t material_generation = 0;
    std::uint64_t residency_generation = 0;
};

struct SceneRestoreResult {
    SceneRestoreStatus status = SceneRestoreStatus::Success;
    std::string diagnostic;

    bool success() const noexcept {
        return status == SceneRestoreStatus::Success;
    }
};

struct SceneRestoreCallbacks {
    // Called only after the Scene commit is visible. Receivers must use their
    // stable Scene owner; no Scene pointer is stored in the notification.
    std::function<void(const SceneRestoreNotification&)>
        scene_data_rebuilt;
    std::function<void(const SceneRestoreNotification&)>
        runtime_resources_requested;
    std::function<void(const SceneRestoreNotification&)>
        previous_runtime_retired;
};

// Two-phase authoring restore. prepare() is read/build-only. commit() swaps in
// the prepared CPU state and keeps the former state available for rollback.
// finalize() advances Play identities and permits retirement of the old state.
class SceneRestoreTransaction {
public:
    SceneRestoreTransaction(
        Scene& scene,
        nexus::editor::PlayIdentityModel& identities,
        SceneRestoreCallbacks callbacks = {});
    ~SceneRestoreTransaction();

    SceneRestoreTransaction(const SceneRestoreTransaction&) = delete;
    SceneRestoreTransaction& operator=(const SceneRestoreTransaction&) = delete;

    SceneRestoreResult prepare(
        const SceneAuthoringSnapshot& snapshot,
        const CandidateAssetResolver& resolver = {});
    SceneRestoreResult commit();
    SceneRestoreResult rollback() noexcept;
    SceneRestoreResult finalize();

    SceneRestorePhase phase() const noexcept { return phase_; }
    const CandidateSceneState* candidate() const noexcept;
    const SceneRestoreNotification& notification() const noexcept {
        return notification_;
    }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    Scene& scene_;
    nexus::editor::PlayIdentityModel& identities_;
    SceneRestoreCallbacks callbacks_;
    SceneRestorePhase phase_ = SceneRestorePhase::Idle;
    SceneRestoreNotification notification_;
};

} // namespace nexus::scene
