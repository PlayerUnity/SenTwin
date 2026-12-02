#include "EditorTaskViewModel.h"

#include <algorithm>

namespace sentwin::editor {

const char* editor_task_type_name(EditorTaskType type) {
    switch (type) {
    case EditorTaskType::ModelImport: return "Model Import";
    case EditorTaskType::ModelReimport: return "Model Reimport";
    case EditorTaskType::ArtifactLoad: return "Artifact Load";
    case EditorTaskType::ChunkLoad: return "Chunk Load";
    case EditorTaskType::GpuUpload: return "GPU Upload";
    case EditorTaskType::TextureUpload: return "Texture Upload";
    case EditorTaskType::ModelDelete: return "Model Delete";
    case EditorTaskType::RegistryRefresh: return "Registry Refresh";
    case EditorTaskType::RuntimeResourceCleanup:
        return "Runtime Resource Cleanup";
    case EditorTaskType::EditorShutdown: return "Editor Shutdown";
    case EditorTaskType::AssetPreview: return "Asset Preview";
    case EditorTaskType::ScriptCompilation: return "C# Script Compilation";
    case EditorTaskType::PlayerBuild: return "Player Build";
    }
    return "Unknown";
}

const char* editor_task_state_name(EditorTaskState state) {
    switch (state) {
    case EditorTaskState::Queued: return "Queued";
    case EditorTaskState::Running: return "Running";
    case EditorTaskState::Waiting: return "Waiting";
    case EditorTaskState::Completed: return "Completed";
    case EditorTaskState::Failed: return "Failed";
    case EditorTaskState::CancelRequested: return "Cancel Requested";
    case EditorTaskState::Cancelled: return "Cancelled";
    }
    return "Unknown";
}

bool editor_task_active(EditorTaskState state) {
    return state == EditorTaskState::Queued ||
        state == EditorTaskState::Running ||
        state == EditorTaskState::Waiting ||
        state == EditorTaskState::CancelRequested;
}

void EditorTaskHistory::update(
    const std::vector<EditorTaskViewModel>& live_tasks) {
    std::unordered_set<std::string> live_ids;
    for (const auto& live : live_tasks) {
        live_ids.insert(live.task_id);
        auto found = std::find_if(tasks_.begin(), tasks_.end(),
            [&live](const auto& task) { return task.task_id == live.task_id; });
        if (found == tasks_.end()) tasks_.push_back(live);
        else *found = live;
        if (live.state == EditorTaskState::Failed && !live.error.empty())
            recent_error_ = live.error;
    }
    for (auto& task : tasks_) {
        if (editor_task_active(task.state) &&
            !live_ids.contains(task.task_id)) {
            task.state = EditorTaskState::Completed;
            task.progress = 1.0f;
            task.progress_known = true;
            task.can_cancel = false;
        }
    }
    size_t finished = static_cast<size_t>(std::count_if(
        tasks_.begin(), tasks_.end(), [](const auto& task) {
            return !editor_task_active(task.state);
        }));
    while (finished > maximum_finished_) {
        const auto found = std::find_if(tasks_.begin(), tasks_.end(),
            [](const auto& task) { return !editor_task_active(task.state); });
        if (found == tasks_.end()) break;
        tasks_.erase(found);
        --finished;
    }
}

} // namespace sentwin::editor
