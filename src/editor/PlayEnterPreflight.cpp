#include "PlayEnterPreflight.h"

namespace sentwin::editor {

namespace {

void add_issue(
    PlayEnterPreflightResult& result,
    PlayEnterPreflightIssueCode code,
    std::string diagnostic,
    std::string subject_id = {}) {
    result.issues.push_back(
        {code, std::move(subject_id), std::move(diagnostic)});
}

} // namespace

PlayEnterPreflightResult evaluate_play_enter_preflight(
    const PlayEnterPreflightInput& input) {
    PlayEnterPreflightResult result;

    if (input.play_state != EditorPlayState::Edit) {
        add_issue(result, PlayEnterPreflightIssueCode::NotInEdit,
            std::string("Play Enter requires Edit state; current state is ") +
                EditorPlayModeController::state_name(input.play_state));
    }
    if (!input.scene_valid) {
        add_issue(result, PlayEnterPreflightIssueCode::SceneInvalid,
            "Play Enter requires a valid current Scene");
    }
    if (input.scene_switch_in_progress) {
        add_issue(result,
            PlayEnterPreflightIssueCode::SceneSwitchInProgress,
            "Play Enter is blocked while a Scene switch is in progress");
    }
    if (input.project_closing) {
        add_issue(result, PlayEnterPreflightIssueCode::ProjectClosing,
            "Play Enter is blocked while the Project is closing");
    }
    if (input.inspector_transaction_active &&
        !input.inspector_transaction_can_finish) {
        add_issue(result,
            PlayEnterPreflightIssueCode::InspectorTransactionActive,
            "Finish or cancel the active Inspector edit before Play");
    }
    if (input.gizmo_transaction_active &&
        !input.gizmo_transaction_can_finish) {
        add_issue(result,
            PlayEnterPreflightIssueCode::GizmoTransactionActive,
            "Finish or cancel the active Gizmo edit before Play");
    }

    for (const PlayBackgroundTaskSnapshot& task : input.background_tasks) {
        if (!task.active) continue;
        if (task.crossing_policy != PlayTaskCrossingPolicy::BlockEnter) {
            result.continuing_task_ids.push_back(task.task_id);
            continue;
        }
        std::string diagnostic = "Background task blocks Play Enter: ";
        diagnostic += task.display_name.empty()
            ? play_background_task_type_name(task.type)
            : task.display_name;
        add_issue(result,
            PlayEnterPreflightIssueCode::BackgroundTaskBlocksEnter,
            std::move(diagnostic), task.task_id);
    }

    if (!input.snapshot_capture_available) {
        add_issue(result, PlayEnterPreflightIssueCode::SnapshotUnavailable,
            "The current Authoring Scene cannot be captured safely");
    }
    if (input.renderer_state != PlayEnterRendererState::Ready) {
        add_issue(result, PlayEnterPreflightIssueCode::RendererNotReady,
            std::string("Renderer is not ready for Play: ") +
                play_enter_renderer_state_name(input.renderer_state));
    }

    result.status = result.issues.empty()
        ? PlayEnterPreflightStatus::Ready
        : PlayEnterPreflightStatus::Blocked;
    return result;
}

const char* play_background_task_type_name(
    PlayBackgroundTaskType type) noexcept {
    switch (type) {
    case PlayBackgroundTaskType::SceneLoad: return "SceneLoad";
    case PlayBackgroundTaskType::SceneSwitch: return "SceneSwitch";
    case PlayBackgroundTaskType::RegistryRebuild: return "RegistryRebuild";
    case PlayBackgroundTaskType::SceneRestore: return "SceneRestore";
    case PlayBackgroundTaskType::ProjectTransition: return "ProjectTransition";
    case PlayBackgroundTaskType::AssetLoad: return "AssetLoad";
    case PlayBackgroundTaskType::ModelLoad: return "ModelLoad";
    case PlayBackgroundTaskType::MeshLoad: return "MeshLoad";
    case PlayBackgroundTaskType::TextureLoad: return "TextureLoad";
    case PlayBackgroundTaskType::GpuUpload: return "GpuUpload";
    case PlayBackgroundTaskType::ChunkUpload: return "ChunkUpload";
    case PlayBackgroundTaskType::Other: return "Other";
    }
    return "Unknown";
}

const char* play_enter_renderer_state_name(
    PlayEnterRendererState state) noexcept {
    switch (state) {
    case PlayEnterRendererState::Ready: return "Ready";
    case PlayEnterRendererState::Initializing: return "Initializing";
    case PlayEnterRendererState::DeviceLost: return "DeviceLost";
    case PlayEnterRendererState::ShuttingDown: return "ShuttingDown";
    case PlayEnterRendererState::Unavailable: return "Unavailable";
    }
    return "Unknown";
}

} // namespace sentwin::editor
