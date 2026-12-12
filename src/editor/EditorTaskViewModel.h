#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

namespace sentwin::editor {

enum class EditorTaskType : uint8_t {
    ModelImport,
    ModelReimport,
    ArtifactLoad,
    ChunkLoad,
    GpuUpload,
    TextureUpload,
    ModelDelete,
    RegistryRefresh,
    RuntimeResourceCleanup,
    EditorShutdown,
    AssetPreview,
    ScriptCompilation,
    PlayerBuild,
};

enum class EditorTaskState : uint8_t {
    Queued,
    Running,
    Waiting,
    Completed,
    Failed,
    CancelRequested,
    Cancelled,
};

struct EditorTaskViewModel {
    std::string task_id;
    EditorTaskType task_type = EditorTaskType::ArtifactLoad;
    std::string asset_uuid;
    std::string display_name;
    EditorTaskState state = EditorTaskState::Queued;
    float progress = 0.0f;
    double elapsed_seconds = 0.0;
    std::string error;
    bool can_cancel = false;
    bool progress_known = true;
};

struct EditorStatusMetrics {
    double fps = 0.0;
    double frame_time_ms = 0.0;
    uint64_t draw_calls = 0;
    uint64_t cpu_resident_bytes = 0;
    uint64_t gpu_resident_bytes = 0;
    uint64_t resident_chunks = 0;
    uint64_t requested_chunks = 0;
};

const char* editor_task_type_name(EditorTaskType type);
const char* editor_task_state_name(EditorTaskState state);
bool editor_task_active(EditorTaskState state);
const EditorTaskViewModel* primary_status_task(std::span<const EditorTaskViewModel> tasks);
const EditorTaskViewModel* primary_status_failure(std::span<const EditorTaskViewModel> tasks);
std::optional<float> measured_status_progress(const EditorTaskViewModel& task);

class EditorTaskHistory {
public:
    explicit EditorTaskHistory(size_t maximum_finished = 100)
        : maximum_finished_(maximum_finished) {}
    void update(const std::vector<EditorTaskViewModel>& live_tasks);
    const std::vector<EditorTaskViewModel>& tasks() const { return tasks_; }
    const std::string& recent_error() const { return recent_error_; }

private:
    size_t maximum_finished_ = 100;
    std::vector<EditorTaskViewModel> tasks_;
    std::string recent_error_;
};

} // namespace sentwin::editor
