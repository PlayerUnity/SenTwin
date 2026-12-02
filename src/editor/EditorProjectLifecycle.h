#pragma once

#include "../core/ProjectContext.h"
#include "../core/ProjectLoader.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sentwin::editor {

class ScriptCompilationService;
class IEditorProjectScriptServices;
}
namespace sentwin::runtime {
class DotNetHost;
class IScriptRuntime;
}
namespace sentwin::editor {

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
    ScriptCompilationService,
    DotNetHost,
    CSharpScriptRuntime,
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

struct EditorProjectScriptCloseResult {
    bool success = true;
    bool timed_out = false;
    std::string diagnostic;
};

class IEditorProjectScriptServices {
public:
    virtual ~IEditorProjectScriptServices() = default;
    virtual const std::string& project_uuid() const noexcept = 0;
    virtual void begin_close() noexcept = 0;
    virtual EditorProjectScriptCloseResult close(
        std::chrono::milliseconds timeout) noexcept = 0;
    virtual ScriptCompilationService* compilation_service() noexcept = 0;
    virtual sentwin::runtime::IScriptRuntime* script_runtime() noexcept = 0;
    virtual std::uint64_t loaded_generation() const noexcept = 0;
};

class EditorProjectLifecycle {
public:
    ~EditorProjectLifecycle();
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
    void bind_editor_dotnet_host(sentwin::runtime::DotNetHost* host) noexcept;
    sentwin::runtime::DotNetHost* editor_dotnet_host() const noexcept;
    bool install_script_services(
        std::unique_ptr<IEditorProjectScriptServices> services,
        std::string* error = nullptr);
    void begin_script_close() noexcept;
    EditorProjectScriptCloseResult release_script_services(
        std::chrono::milliseconds timeout = std::chrono::seconds(2)) noexcept;
    ScriptCompilationService* script_compilation_service() const noexcept;
    sentwin::runtime::IScriptRuntime* script_runtime() const noexcept;
    std::uint64_t script_module_generation() const noexcept;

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
    sentwin::runtime::DotNetHost* dotnet_host_ = nullptr;
    std::unique_ptr<IEditorProjectScriptServices> script_services_;
};

const char* editor_project_state_name(EditorProjectState state);
const char* editor_project_stage_name(EditorProjectInitializationStage stage);

} // namespace sentwin::editor
