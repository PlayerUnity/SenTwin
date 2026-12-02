#pragma once

#include "EditorProjectLifecycle.h"
#include "ScriptCompilationService.h"
#include "../core/EditorRuntimeContext.h"
#include "../runtime/CSharpScriptRuntime.h"
#include "../runtime/DotNetHost.h"

#include <memory>

namespace sentwin::editor {

class EditorProjectScriptServices final
    : public IEditorProjectScriptServices {
public:
    static std::unique_ptr<EditorProjectScriptServices> create(
        const sentwin::core::EditorRuntimeContext& editor_context,
        const sentwin::core::ProjectContext& project_context,
        std::uint64_t project_generation,
        sentwin::runtime::DotNetHost& dotnet_host,
        ScriptCompilationService::ArtifactPublisher artifact_publisher,
        std::shared_ptr<sentwin::runtime::ICSharpScriptHost> managed_host = {},
        std::string* error = nullptr);

    ~EditorProjectScriptServices() override;
    const std::string& project_uuid() const noexcept override {
        return project_uuid_;
    }
    void begin_close() noexcept override;
    EditorProjectScriptCloseResult close(
        std::chrono::milliseconds timeout) noexcept override;
    ScriptCompilationService* compilation_service() noexcept override {
        return compilation_service_.get();
    }
    sentwin::runtime::IScriptRuntime* script_runtime() noexcept override {
        return script_runtime_.get();
    }
    std::uint64_t loaded_generation() const noexcept override;

private:
    explicit EditorProjectScriptServices(std::string project_uuid)
        : project_uuid_(std::move(project_uuid)) {}

    std::string project_uuid_;
    std::unique_ptr<ScriptCompilationService> compilation_service_;
    std::unique_ptr<sentwin::runtime::CSharpScriptRuntime> script_runtime_;
    bool closing_ = false;
};

} // namespace sentwin::editor
