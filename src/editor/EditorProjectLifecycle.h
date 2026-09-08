#pragma once

#include "../core/ProjectContext.h"
#include "../core/ProjectLoader.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace nexus::editor {

enum class EditorProjectState : uint8_t {
    Unloaded,
    Loading,
    Loaded,
    Closing,
    Closed,
    Failed,
};

enum class EditorProjectInitializationStage : uint8_t {
    ProjectValidated,
    ProjectLog,
    AssetManager,
    AssetRegistry,
    ArtifactRegistry,
    SceneSession,
    Renderer,
};

enum class EditorProjectLifecycleError : uint8_t {
    None,
    InvalidState,
    ProjectLoadFailed,
    InitializationOrder,
    InitializationCancelled,
    InitializationFailed,
};

struct EditorProjectLifecycleResult {
    EditorProjectLifecycleError error = EditorProjectLifecycleError::None;
    std::string message;
    core::ProjectLoadResult project_load;
    bool success = false;
};

class EditorProjectLifecycle {
public:
    EditorProjectLifecycleResult load(
        const std::filesystem::path& project_file);
    EditorProjectLifecycleResult accept_loaded_project(
        core::ProjectLoadResult loaded_project);
    bool accept_development_project(
        core::ProjectContext project_context,
        std::string* error = nullptr);

    bool mark_initialized(
        EditorProjectInitializationStage stage,
        std::string* error = nullptr);
    void request_cancel();
    bool fail(std::string message);
    bool begin_close(std::string* error = nullptr);
    bool cancel_close(std::string* error = nullptr);
    bool complete_close(std::string* error = nullptr);

    EditorProjectState state() const;
    bool cancellation_requested() const;
    std::optional<core::ProjectContext> project_context() const;
    std::vector<EditorProjectInitializationStage> initialized_stages() const;
    std::uint64_t operation_token() const;
    const std::string& last_error() const { return last_error_; }

private:
    bool begin_loaded_context(
        core::ProjectLoadResult loaded_project,
        std::string* error);

    mutable std::mutex mutex_;
    EditorProjectState state_ = EditorProjectState::Unloaded;
    std::optional<core::ProjectContext> project_context_;
    std::vector<EditorProjectInitializationStage> initialized_stages_;
    std::atomic<bool> cancel_requested_{false};
    std::uint64_t operation_token_ = 0;
    std::string last_error_;
};

const char* editor_project_state_name(EditorProjectState state);
const char* editor_project_stage_name(EditorProjectInitializationStage stage);

} // namespace nexus::editor
