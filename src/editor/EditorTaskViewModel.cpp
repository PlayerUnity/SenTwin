#include "EditorTaskViewModel.h"

#include <algorithm>
#include <cmath>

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

namespace {
const EditorTaskViewModel* primary_status_item(std::span<const EditorTaskViewModel> tasks, bool failures) {
    const auto priority = [](EditorTaskType type) {
        switch (type) {
        case EditorTaskType::EditorShutdown: return 0;
        case EditorTaskType::PlayerBuild: return 1;
        case EditorTaskType::ModelImport:
        case EditorTaskType::ModelReimport: return 2;
        case EditorTaskType::ScriptCompilation: return 3;
        case EditorTaskType::ModelDelete:
        case EditorTaskType::RegistryRefresh: return 4;
        case EditorTaskType::ArtifactLoad: return 5;
        default: return 6;
        }
    };
    const EditorTaskViewModel* primary = nullptr;
    for (const auto& task : tasks) {
        if (failures ? task.state != EditorTaskState::Failed : !editor_task_active(task.state)) continue;
        if (!primary || priority(task.task_type) < priority(primary->task_type) ||
            (priority(task.task_type) == priority(primary->task_type) &&
                task.state == EditorTaskState::Running && primary->state != EditorTaskState::Running))
            primary = &task;
    }
    return primary;
}
} // namespace

const EditorTaskViewModel* primary_status_task(std::span<const EditorTaskViewModel> tasks) {
    return primary_status_item(tasks, false);
}

const EditorTaskViewModel* primary_status_failure(std::span<const EditorTaskViewModel> tasks) {
    return primary_status_item(tasks, true);
}

std::optional<float> measured_status_progress(const EditorTaskViewModel& task) {
    if (!editor_task_active(task.state) || !task.progress_known || !std::isfinite(task.progress)) return {};
    // The other producers publish a stage estimate or an indeterminate state.
    // Chunk residency and individual GPU preparation report actual work counts.
    if (task.task_type != EditorTaskType::ChunkLoad && task.task_type != EditorTaskType::GpuUpload) return {};
    return std::clamp(task.progress, 0.0f, 1.0f);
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
