#include "editor/PlayEnterPreflight.h"

#include <algorithm>
#include <iostream>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

bool contains_issue(
    const sentwin::editor::PlayEnterPreflightResult& result,
    sentwin::editor::PlayEnterPreflightIssueCode code) {
    return std::ranges::any_of(result.issues,
        [code](const auto& issue) { return issue.code == code; });
}

} // namespace

int main() {
    using namespace sentwin::editor;
    bool passed = true;

    PlayEnterPreflightInput ready;
    ready.play_state = EditorPlayState::Edit;
    ready.scene_valid = true;
    ready.snapshot_capture_available = true;
    ready.renderer_state = PlayEnterRendererState::Ready;
    ready.background_tasks = {
        {"model-a", "Loading Model A", PlayBackgroundTaskType::ModelLoad,
            PlayTaskCrossingPolicy::ContinueCacheOnly, true},
        {"texture-a", "Loading Texture A",
            PlayBackgroundTaskType::TextureLoad,
            PlayTaskCrossingPolicy::Continue, true},
        {"old-upload", "Completed Upload",
            PlayBackgroundTaskType::GpuUpload,
            PlayTaskCrossingPolicy::BlockEnter, false},
    };

    const auto ready_result = evaluate_play_enter_preflight(ready);
    passed &= require(ready_result.ready() && ready_result.issues.empty(),
        "Valid Play Enter preflight was blocked");
    passed &= require(ready_result.continuing_task_ids.size() == 2,
        "Safe asset tasks were not classified as continuing");
    passed &= require(ready.play_state == EditorPlayState::Edit,
        "Preflight changed the caller's Play state");

    PlayEnterPreflightInput finishable_edit = ready;
    finishable_edit.inspector_transaction_active = true;
    finishable_edit.inspector_transaction_can_finish = true;
    passed &= require(
        evaluate_play_enter_preflight(finishable_edit).ready(),
        "A transaction explicitly finishable by Enter orchestration blocked Play");

    PlayEnterPreflightInput blocked = ready;
    blocked.play_state = EditorPlayState::Paused;
    blocked.scene_valid = false;
    blocked.scene_switch_in_progress = true;
    blocked.project_closing = true;
    blocked.inspector_transaction_active = true;
    blocked.gizmo_transaction_active = true;
    blocked.snapshot_capture_available = false;
    blocked.renderer_state = PlayEnterRendererState::DeviceLost;
    blocked.background_tasks.push_back(
        {"scene-load", "Opening Another Scene",
            PlayBackgroundTaskType::SceneLoad,
            PlayTaskCrossingPolicy::BlockEnter, true});

    const auto blocked_result = evaluate_play_enter_preflight(blocked);
    passed &= require(!blocked_result.ready(),
        "Invalid Play Enter preflight was accepted");
    passed &= require(blocked_result.issues.size() == 9,
        "Preflight did not report every independent blocker");
    passed &= require(contains_issue(blocked_result,
            PlayEnterPreflightIssueCode::NotInEdit) &&
        contains_issue(blocked_result,
            PlayEnterPreflightIssueCode::SceneInvalid) &&
        contains_issue(blocked_result,
            PlayEnterPreflightIssueCode::SceneSwitchInProgress) &&
        contains_issue(blocked_result,
            PlayEnterPreflightIssueCode::ProjectClosing) &&
        contains_issue(blocked_result,
            PlayEnterPreflightIssueCode::InspectorTransactionActive) &&
        contains_issue(blocked_result,
            PlayEnterPreflightIssueCode::GizmoTransactionActive) &&
        contains_issue(blocked_result,
            PlayEnterPreflightIssueCode::BackgroundTaskBlocksEnter) &&
        contains_issue(blocked_result,
            PlayEnterPreflightIssueCode::SnapshotUnavailable) &&
        contains_issue(blocked_result,
            PlayEnterPreflightIssueCode::RendererNotReady),
        "Preflight issue categories are incomplete");
    const auto scene_task_issue = std::ranges::find_if(
        blocked_result.issues, [](const auto& issue) {
            return issue.code ==
                PlayEnterPreflightIssueCode::BackgroundTaskBlocksEnter;
        });
    passed &= require(scene_task_issue != blocked_result.issues.end() &&
            scene_task_issue->subject_id == "scene-load" &&
            scene_task_issue->diagnostic.find("Opening Another Scene") !=
                std::string::npos,
        "Blocking task diagnostic lost its stable identity/name");

    PlayEnterPreflightInput registry = ready;
    registry.background_tasks = {
        {"registry-42", {}, PlayBackgroundTaskType::RegistryRebuild,
            PlayTaskCrossingPolicy::BlockEnter, true}};
    const auto registry_result = evaluate_play_enter_preflight(registry);
    passed &= require(!registry_result.ready() &&
            registry_result.issues.size() == 1 &&
            registry_result.issues.front().diagnostic.find(
                "RegistryRebuild") != std::string::npos,
        "Registry rebuild did not block Play with a useful diagnostic");

    return passed ? 0 : 1;
}
