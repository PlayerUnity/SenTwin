#pragma once

#include "EditorTaskViewModel.h"
#include "ProjectAssetEventQueue.h"
#include "ScriptCompileJob.h"
#include "ScriptCompilationQuery.h"
#include "../assets/registry/AssetRegistry.h"
#include "../core/EditorRuntimeContext.h"
#include "../core/ProjectContext.h"
#include "../runtime/ScriptDiagnostic.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <mutex>
#include <string>
#include <vector>

namespace sentwin::editor {

class ScriptCompilationService : public IScriptCompilationQuery {
public:
    using Clock = std::function<std::chrono::steady_clock::time_point()>;
    using ArtifactPublisher = std::function<bool(
        const ScriptCompileResult&, std::string*)>;

    explicit ScriptCompilationService(
        ScriptCompileJob::Runner runner = {}, Clock clock = {});
    ~ScriptCompilationService();
    ScriptCompilationService(const ScriptCompilationService&) = delete;
    ScriptCompilationService& operator=(const ScriptCompilationService&) = delete;

    void configure(
        const sentwin::core::EditorRuntimeContext& editor_context,
        const sentwin::core::ProjectContext& project_context,
        std::uint64_t project_generation,
        ArtifactPublisher artifact_publisher);
    void begin_project_close();
    void notify_asset_event(const ProjectAssetEvent& event);
    void request_compile();
    void set_runtime_active(bool active) { runtime_active_ = active; }
    void set_source_events_pending(bool pending) { source_events_pending_ = pending; }
    bool waiting_for_stop() const { return deferred_result_.has_value(); }
    void update(const sentwin::assets::AssetRegistry& source_registry);
    void request_cancel();
    bool wait_for_close(
        std::chrono::milliseconds timeout,
        std::string* diagnostic = nullptr) noexcept;
    const std::string& project_uuid() const noexcept {
        return project_context_.project_uuid;
    }

    ScriptCompileJobState state() const;
    const std::vector<ScriptCompileDiagnostic>& diagnostics() const {
        return diagnostics_;
    }
    const ScriptCompileMetrics& metrics() const { return metrics_; }
    const std::vector<sentwin::runtime::ScriptDiagnostic>&
    script_diagnostics() const noexcept { return script_diagnostics_; }
    sentwin::runtime::ScriptStatistics script_statistics() const noexcept {
        sentwin::runtime::ScriptStatistics value;
        value.compile_ms = metrics_.compile_ms;
        return value;
    }
    std::optional<EditorTaskViewModel> task_view() const;
    ScriptCompilationSnapshot script_compilation_snapshot() const override;

private:
    static bool affects_csharp(const ProjectAssetEvent& event);
    void start_pending(const sentwin::assets::AssetRegistry& source_registry);
    void finish(ScriptCompileResult result);
    bool current_result(const ScriptCompileResult& result) const;

    Clock clock_;
    ScriptCompileJob job_;
    sentwin::core::EditorRuntimeContext editor_context_{};
    sentwin::core::ProjectContext project_context_{};
    ArtifactPublisher artifact_publisher_;
    std::uint64_t project_generation_ = 0;
    std::uint64_t next_compile_generation_ = 1;
    std::uint64_t active_compile_generation_ = 0;
    bool configured_ = false;
    bool closing_ = false;
    bool close_timed_out_ = false;
    bool pending_ = false;
    bool runtime_active_ = false, source_events_pending_ = false;
    std::optional<ScriptCompileResult> deferred_result_;
    bool active_obsolete_ = false;
    std::chrono::steady_clock::time_point ready_at_{};
    std::chrono::steady_clock::time_point started_at_{};
    ScriptCompileJobState visible_state_ = ScriptCompileJobState::Idle;
    std::vector<ScriptCompileDiagnostic> diagnostics_;
    std::vector<sentwin::runtime::ScriptDiagnostic> script_diagnostics_;
    ScriptCompileMetrics metrics_{};
    std::string last_error_;
    mutable std::mutex snapshot_mutex_;
    ScriptCompilationSnapshot published_snapshot_{};
    static constexpr std::chrono::milliseconds kDebounce{350};
};

} // namespace sentwin::editor
