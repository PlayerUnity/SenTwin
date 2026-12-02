#include "EditorProjectScriptServices.h"

#include "../core/Log.h"

#include <algorithm>

namespace sentwin::editor {

std::unique_ptr<EditorProjectScriptServices>
EditorProjectScriptServices::create(
    const sentwin::core::EditorRuntimeContext& editor_context,
    const sentwin::core::ProjectContext& project_context,
    std::uint64_t project_generation,
    sentwin::runtime::DotNetHost& dotnet_host,
    ScriptCompilationService::ArtifactPublisher artifact_publisher,
    std::shared_ptr<sentwin::runtime::ICSharpScriptHost> managed_host,
    std::string* error) {
    if (project_context.project_uuid.empty() || project_generation == 0) {
        if (error) *error = "Project Script services require a valid Project identity";
        return nullptr;
    }
    auto services = std::unique_ptr<EditorProjectScriptServices>(
        new EditorProjectScriptServices(project_context.project_uuid));

    // Project-owned compilation is configured before the Editor-owned CLR is
    // initialized, matching the startup contract.
    services->compilation_service_ =
        std::make_unique<ScriptCompilationService>();
    services->compilation_service_->configure(
        editor_context, project_context, project_generation,
        std::move(artifact_publisher));

    const auto initialized = dotnet_host.initialize(editor_context.runtime_resources());
    if (!initialized.success()) {
        if (error) *error = std::string("Cannot initialize .NET Runtime [") +
            sentwin::runtime::dotnet_host_error_name(initialized.error) +
            "]: " + initialized.diagnostic;
        services->compilation_service_->begin_project_close();
        return nullptr;
    }
    if (!initialized.already_initialized)
        SENTWIN_INFO(".NET Runtime initialized");

    if (!managed_host) managed_host = dotnet_host.create_script_host();
    if (!managed_host) {
        if (error) *error =
            "Managed C# Script host adapter is unavailable after .NET initialization";
        services->compilation_service_->begin_project_close();
        return nullptr;
    }

    services->script_runtime_ =
        std::make_unique<sentwin::runtime::CSharpScriptRuntime>(
            project_context.project_uuid,
            *services->compilation_service_, std::move(managed_host));
    return services;
}

EditorProjectScriptServices::~EditorProjectScriptServices() = default;

void EditorProjectScriptServices::begin_close() noexcept {
    if (closing_) return;
    closing_ = true;
    if (compilation_service_)
        compilation_service_->begin_project_close();
}

EditorProjectScriptCloseResult EditorProjectScriptServices::close(
    std::chrono::milliseconds timeout) noexcept {
    begin_close();
    const auto started = std::chrono::steady_clock::now();
    std::string diagnostic;
    if (compilation_service_ &&
        !compilation_service_->wait_for_close(timeout, &diagnostic)) {
        SENTWIN_ERROR("ScriptDiagnostic UnloadFailed: {}", diagnostic);
        return {false, true, std::move(diagnostic)};
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started);
    const auto remaining = elapsed < timeout
        ? timeout - elapsed : std::chrono::milliseconds::zero();
    if (script_runtime_) {
        const auto stopped = script_runtime_->shutdown_for(remaining);
        if (!stopped.success()) {
            diagnostic = stopped.diagnostic.empty()
                ? "C# Script Runtime shutdown failed" : stopped.diagnostic;
            SENTWIN_ERROR("ScriptDiagnostic UnloadFailed: {}", diagnostic);
            return {false,
                diagnostic.find("Timed out") != std::string::npos,
                std::move(diagnostic)};
        }
    }
    script_runtime_.reset();
    compilation_service_.reset();
    return {};
}

std::uint64_t EditorProjectScriptServices::loaded_generation() const noexcept {
    return script_runtime_
        ? script_runtime_->reload_snapshot().loaded_generation : 0;
}

} // namespace sentwin::editor
