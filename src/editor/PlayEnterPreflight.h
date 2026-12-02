#pragma once

#include "EditorPlayModeController.h"

#include <cstdint>
#include <string>
#include <vector>

namespace sentwin::editor {

enum class PlayEnterRendererState : std::uint8_t {
    Ready,
    Initializing,
    DeviceLost,
    ShuttingDown,
    Unavailable,
};

enum class PlayBackgroundTaskType : std::uint8_t {
    SceneLoad,
    SceneSwitch,
    RegistryRebuild,
    SceneRestore,
    ProjectTransition,
    AssetLoad,
    ModelLoad,
    MeshLoad,
    TextureLoad,
    GpuUpload,
    ChunkUpload,
    Other,
};

enum class PlayTaskCrossingPolicy : std::uint8_t {
    Continue,
    ContinueCacheOnly,
    BlockEnter,
};

struct PlayBackgroundTaskSnapshot {
    std::string task_id;
    std::string display_name;
    PlayBackgroundTaskType type = PlayBackgroundTaskType::Other;
    PlayTaskCrossingPolicy crossing_policy =
        PlayTaskCrossingPolicy::BlockEnter;
    bool active = true;
};

struct PlayEnterPreflightInput {
    EditorPlayState play_state = EditorPlayState::Edit;
    bool scene_valid = false;
    bool scene_switch_in_progress = false;
    bool project_closing = false;
    bool inspector_transaction_active = false;
    bool gizmo_transaction_active = false;
    // Enter orchestration may declare an active edit safely finishable. The
    // default remains conservative for callers that only perform preflight.
    bool inspector_transaction_can_finish = false;
    bool gizmo_transaction_can_finish = false;
    bool snapshot_capture_available = false;
    PlayEnterRendererState renderer_state =
        PlayEnterRendererState::Unavailable;
    std::vector<PlayBackgroundTaskSnapshot> background_tasks;
};

enum class PlayEnterPreflightIssueCode : std::uint8_t {
    NotInEdit,
    SceneInvalid,
    SceneSwitchInProgress,
    ProjectClosing,
    InspectorTransactionActive,
    GizmoTransactionActive,
    BackgroundTaskBlocksEnter,
    SnapshotUnavailable,
    RendererNotReady,
};

struct PlayEnterPreflightIssue {
    PlayEnterPreflightIssueCode code =
        PlayEnterPreflightIssueCode::SceneInvalid;
    std::string subject_id;
    std::string diagnostic;
};

enum class PlayEnterPreflightStatus : std::uint8_t {
    Ready,
    Blocked,
};

struct PlayEnterPreflightResult {
    PlayEnterPreflightStatus status = PlayEnterPreflightStatus::Blocked;
    std::vector<PlayEnterPreflightIssue> issues;
    std::vector<std::string> continuing_task_ids;

    bool ready() const noexcept {
        return status == PlayEnterPreflightStatus::Ready;
    }
};

// Performs only read-only classification. It does not transition Play state,
// capture a Snapshot, cancel/adopt a task, or mutate a Generation.
PlayEnterPreflightResult evaluate_play_enter_preflight(
    const PlayEnterPreflightInput& input);

const char* play_background_task_type_name(
    PlayBackgroundTaskType type) noexcept;
const char* play_enter_renderer_state_name(
    PlayEnterRendererState state) noexcept;

} // namespace sentwin::editor
