#include "../../src/editor/EditorTaskViewModel.h"

#include <iostream>

namespace {
bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}
} // namespace

int main() {
    using namespace sentwin::editor;
    bool passed = true;
    passed &= require(
        std::string(editor_task_type_name(EditorTaskType::ModelImport)) ==
            "Model Import" &&
        std::string(editor_task_type_name(EditorTaskType::ModelReimport)) ==
            "Model Reimport" &&
        std::string(editor_task_type_name(EditorTaskType::ArtifactLoad)) ==
            "Artifact Load" &&
        std::string(editor_task_type_name(EditorTaskType::ChunkLoad)) ==
            "Chunk Load" &&
        std::string(editor_task_type_name(EditorTaskType::GpuUpload)) ==
            "GPU Upload" &&
        std::string(editor_task_type_name(EditorTaskType::TextureUpload)) ==
            "Texture Upload" &&
        std::string(editor_task_type_name(EditorTaskType::ModelDelete)) ==
            "Model Delete" &&
        std::string(editor_task_type_name(EditorTaskType::RegistryRefresh)) ==
            "Registry Refresh" &&
        std::string(editor_task_type_name(
            EditorTaskType::RuntimeResourceCleanup)) ==
            "Runtime Resource Cleanup" &&
        std::string(editor_task_type_name(EditorTaskType::EditorShutdown)) ==
            "Editor Shutdown",
        "Editor task type coverage is incomplete");
    passed &= require(
        editor_task_active(EditorTaskState::Queued) &&
        editor_task_active(EditorTaskState::Running) &&
        editor_task_active(EditorTaskState::Waiting) &&
        !editor_task_active(EditorTaskState::Completed) &&
        !editor_task_active(EditorTaskState::Failed),
        "Editor task active-state classification is invalid");

    const auto task = [](std::string id, EditorTaskState state,
                         std::string error = {}) {
        EditorTaskViewModel result;
        result.task_id = std::move(id);
        result.state = state;
        result.error = std::move(error);
        result.can_cancel = editor_task_active(state);
        return result;
    };
    EditorTaskHistory history(4);

    // Successful jobs disappear from the live snapshot and become Completed.
    history.update({task("success", EditorTaskState::Running)});
    history.update({});
    passed &= require(
        history.tasks().front().state == EditorTaskState::Completed,
        "Successful task was not retained as Completed");

    // Failed jobs preserve their diagnostic as the most recent error.
    history.update({task("failure", EditorTaskState::Failed, "parse failed")});
    passed &= require(history.recent_error() == "parse failed",
        "Failed task diagnostic was not retained");

    // Explicit cancellation remains distinct from successful completion.
    history.update({task("cancel", EditorTaskState::Cancelled)});
    passed &= require(history.tasks().back().state == EditorTaskState::Cancelled,
        "Cancelled task was not classified correctly");

    // A rejected stale result remains a failure and exposes its reason.
    history.update({task("stale", EditorTaskState::Failed,
                         "Registry Generation changed; stale result rejected")});
    passed &= require(
        history.recent_error().find("stale result") != std::string::npos,
        "Stale result rejection was not exposed");

    // Resource deletion cancels dependent work without converting it to success.
    history.update({task("deleted-asset", EditorTaskState::Cancelled,
                         "Asset deleted")});
    passed &= require(
        history.tasks().back().state == EditorTaskState::Cancelled,
        "Resource deletion did not cancel dependent task");

    // Shutdown is a live, indeterminate task and history remains bounded.
    EditorTaskViewModel shutdown = task(
        "shutdown", EditorTaskState::Waiting);
    shutdown.task_type = EditorTaskType::EditorShutdown;
    shutdown.progress_known = false;
    history.update({shutdown});
    passed &= require(
        editor_task_active(history.tasks().back().state) &&
            !history.tasks().back().progress_known &&
            history.tasks().size() <= 5,
        "Editor shutdown task or bounded history is invalid");
    return passed ? 0 : 1;
}
