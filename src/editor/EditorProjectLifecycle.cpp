#include "EditorProjectLifecycle.h"

#include <array>

namespace sentwin::editor {
namespace {
constexpr std::array kInitializationOrder{
    EditorProjectInitializationStage::ProjectValidated,
    EditorProjectInitializationStage::ProjectLog,
    EditorProjectInitializationStage::AssetManager,
    EditorProjectInitializationStage::AssetRegistry,
    EditorProjectInitializationStage::ArtifactRegistry,
    EditorProjectInitializationStage::ScriptCompilationService,
    EditorProjectInitializationStage::DotNetHost,
    EditorProjectInitializationStage::CSharpScriptRuntime,
    EditorProjectInitializationStage::SceneSession,
    EditorProjectInitializationStage::Renderer,
};
}

EditorProjectLifecycle::~EditorProjectLifecycle() {
    if (!script_services_) return;
    script_services_->begin_close();
    const auto closed = script_services_->close(std::chrono::milliseconds{0});
    if (closed.success)
        script_services_.reset();
    else
        // A still-running Managed call owns its state. Deliberately retain it
        // until process teardown instead of destructing live interop objects.
        (void)script_services_.release();
}

EditorProjectLifecycleResult EditorProjectLifecycle::load(
    const std::filesystem::path& project_file) {
    return accept_loaded_project(core::ProjectLoader::load(project_file));
}

EditorProjectLifecycleResult EditorProjectLifecycle::accept_loaded_project(
    core::ProjectLoadResult loaded_project) {
    EditorProjectLifecycleResult result;
    result.project_load = loaded_project;
    if (!loaded_project.success) {
        std::lock_guard lock(mutex_);
        state_ = EditorProjectState::Failed;
        last_error_ = loaded_project.message;
        result.error = EditorProjectLifecycleError::ProjectLoadFailed;
        result.message = loaded_project.message;
        return result;
    }
    std::string error;
    if (!begin_loaded_context(std::move(loaded_project), &error)) {
        result.error = EditorProjectLifecycleError::InvalidState;
        result.message = std::move(error);
        return result;
    }
    result.success = true;
    result.project_load.success = true;
    return result;
}

bool EditorProjectLifecycle::accept_development_project(
    core::ProjectContext project_context, std::string* error) {
    core::ProjectLoadResult loaded;
    loaded.success = true;
    loaded.context = std::move(project_context);
    return begin_loaded_context(std::move(loaded), error);
}

bool EditorProjectLifecycle::begin_loaded_context(
    core::ProjectLoadResult loaded_project, std::string* error) {
    std::lock_guard lock(mutex_);
    if (state_ != EditorProjectState::Unloaded &&
        state_ != EditorProjectState::Closed) {
        if (error) *error = "A Project lifecycle is already active";
        return false;
    }
    state_ = EditorProjectState::Loading;
    ++operation_token_;
    project_context_ = std::move(loaded_project.context);
    initialized_stages_.clear();
    initialized_stages_.push_back(
        EditorProjectInitializationStage::ProjectValidated);
    cancel_requested_ = false;
    last_error_.clear();
    return true;
}

bool EditorProjectLifecycle::mark_initialized(
    EditorProjectInitializationStage stage, std::string* error) {
    std::lock_guard lock(mutex_);
    if (state_ != EditorProjectState::Loading) {
        if (error) *error = "Project is not in Loading state";
        return false;
    }
    if (cancel_requested_) {
        state_ = EditorProjectState::Failed;
        last_error_ = "Project initialization was cancelled";
        if (error) *error = last_error_;
        return false;
    }
    const size_t expected = initialized_stages_.size();
    if (expected >= kInitializationOrder.size() ||
        kInitializationOrder[expected] != stage) {
        last_error_ = "Project initialization stage is out of order";
        state_ = EditorProjectState::Failed;
        if (error) *error = last_error_;
        return false;
    }
    initialized_stages_.push_back(stage);
    if (stage == EditorProjectInitializationStage::Renderer)
        state_ = EditorProjectState::Loaded;
    return true;
}

void EditorProjectLifecycle::request_cancel() { cancel_requested_ = true; }

bool EditorProjectLifecycle::fail(std::string message) {
    std::lock_guard lock(mutex_);
    if (state_ != EditorProjectState::Loading &&
        state_ != EditorProjectState::Closing)
        return false;
    last_error_ = std::move(message);
    state_ = EditorProjectState::Failed;
    return true;
}

bool EditorProjectLifecycle::begin_close(std::string* error) {
    std::lock_guard lock(mutex_);
    if (state_ == EditorProjectState::Closing) return true;
    if (state_ != EditorProjectState::Loaded &&
        state_ != EditorProjectState::Loading &&
        state_ != EditorProjectState::Failed) {
        if (error) *error = "Project cannot begin closing from its current state";
        return false;
    }
    cancel_requested_ = true;
    state_ = EditorProjectState::Closing;
    ++operation_token_;
    return true;
}

bool EditorProjectLifecycle::cancel_close(std::string* error) {
    std::lock_guard lock(mutex_);
    if (state_ != EditorProjectState::Closing) {
        if (error) *error = "Project is not in Closing state";
        return false;
    }
    cancel_requested_ = false;
    state_ = EditorProjectState::Loaded;
    ++operation_token_;
    return true;
}

bool EditorProjectLifecycle::complete_close(std::string* error) {
    std::lock_guard lock(mutex_);
    if (state_ != EditorProjectState::Closing) {
        if (error) *error = "Project is not in Closing state";
        return false;
    }
    if (script_services_) {
        if (error) *error =
            "Project Script services must be released before ProjectContext";
        return false;
    }
    initialized_stages_.clear();
    project_context_.reset();
    cancel_requested_ = false;
    state_ = EditorProjectState::Closed;
    ++operation_token_;
    return true;
}

void EditorProjectLifecycle::bind_editor_dotnet_host(
    sentwin::runtime::DotNetHost* host) noexcept {
    std::lock_guard lock(mutex_);
    dotnet_host_ = host;
}

sentwin::runtime::DotNetHost*
EditorProjectLifecycle::editor_dotnet_host() const noexcept {
    std::lock_guard lock(mutex_);
    return dotnet_host_;
}

bool EditorProjectLifecycle::install_script_services(
    std::unique_ptr<IEditorProjectScriptServices> services,
    std::string* error) {
    std::lock_guard lock(mutex_);
    if (state_ != EditorProjectState::Loading || !project_context_) {
        if (error) *error = "Project is not accepting Script services";
        return false;
    }
    if (!services || services->project_uuid() != project_context_->project_uuid) {
        if (error) *error =
            "Project Script services belong to a different Project";
        return false;
    }
    if (script_services_) {
        if (error) *error = "Project Script services are already installed";
        return false;
    }
    const std::size_t expected = initialized_stages_.size();
    if (expected >= kInitializationOrder.size() ||
        kInitializationOrder[expected] !=
            EditorProjectInitializationStage::ScriptCompilationService) {
        if (error) *error = "Project Script services are out of order";
        return false;
    }
    initialized_stages_.push_back(
        EditorProjectInitializationStage::ScriptCompilationService);
    initialized_stages_.push_back(
        EditorProjectInitializationStage::DotNetHost);
    initialized_stages_.push_back(
        EditorProjectInitializationStage::CSharpScriptRuntime);
    script_services_ = std::move(services);
    return true;
}

void EditorProjectLifecycle::begin_script_close() noexcept {
    std::lock_guard lock(mutex_);
    if (script_services_) script_services_->begin_close();
}

EditorProjectScriptCloseResult
EditorProjectLifecycle::release_script_services(
    std::chrono::milliseconds timeout) noexcept {
    std::unique_lock lock(mutex_);
    if (!script_services_) return {};
    IEditorProjectScriptServices* services = script_services_.get();
    lock.unlock();
    services->begin_close();
    auto result = services->close(timeout);
    lock.lock();
    if (result.success && script_services_.get() == services)
        script_services_.reset();
    else if (!result.success)
        last_error_ = result.diagnostic;
    return result;
}

ScriptCompilationService*
EditorProjectLifecycle::script_compilation_service() const noexcept {
    std::lock_guard lock(mutex_);
    return script_services_ ? script_services_->compilation_service() : nullptr;
}

sentwin::runtime::IScriptRuntime*
EditorProjectLifecycle::script_runtime() const noexcept {
    std::lock_guard lock(mutex_);
    return script_services_ ? script_services_->script_runtime() : nullptr;
}

std::uint64_t EditorProjectLifecycle::script_module_generation() const noexcept {
    std::lock_guard lock(mutex_);
    return script_services_ ? script_services_->loaded_generation() : 0;
}

EditorProjectState EditorProjectLifecycle::state() const {
    std::lock_guard lock(mutex_);
    return state_;
}

bool EditorProjectLifecycle::cancellation_requested() const {
    return cancel_requested_.load();
}

std::optional<core::ProjectContext>
EditorProjectLifecycle::project_context() const {
    std::lock_guard lock(mutex_);
    return project_context_;
}

std::vector<EditorProjectInitializationStage>
EditorProjectLifecycle::initialized_stages() const {
    std::lock_guard lock(mutex_);
    return initialized_stages_;
}

std::uint64_t EditorProjectLifecycle::operation_token() const {
    std::lock_guard lock(mutex_);
    return operation_token_;
}

const char* editor_project_state_name(EditorProjectState state) {
    switch (state) {
    case EditorProjectState::Unloaded: return "Unloaded";
    case EditorProjectState::Loading: return "Loading";
    case EditorProjectState::Loaded: return "Loaded";
    case EditorProjectState::Closing: return "Closing";
    case EditorProjectState::Closed: return "Closed";
    case EditorProjectState::Failed: return "Failed";
    }
    return "Unknown";
}

const char* editor_project_stage_name(
    EditorProjectInitializationStage stage) {
    switch (stage) {
    case EditorProjectInitializationStage::ProjectValidated:
        return "ProjectValidated";
    case EditorProjectInitializationStage::ProjectLog: return "ProjectLog";
    case EditorProjectInitializationStage::AssetManager: return "AssetManager";
    case EditorProjectInitializationStage::AssetRegistry: return "AssetRegistry";
    case EditorProjectInitializationStage::ArtifactRegistry:
        return "ArtifactRegistry";
    case EditorProjectInitializationStage::ScriptCompilationService:
        return "ScriptCompilationService";
    case EditorProjectInitializationStage::DotNetHost: return "DotNetHost";
    case EditorProjectInitializationStage::CSharpScriptRuntime:
        return "CSharpScriptRuntime";
    case EditorProjectInitializationStage::SceneSession: return "SceneSession";
    case EditorProjectInitializationStage::Renderer: return "Renderer";
    }
    return "Unknown";
}

} // namespace sentwin::editor
