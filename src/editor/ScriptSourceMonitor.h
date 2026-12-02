#pragma once
#include "ScriptSourceState.h"
#include "ScriptCompilationQuery.h"
#include "../core/ProjectContext.h"
#include <future>
#include <chrono>
#include <algorithm>
#include <memory>

namespace sentwin::editor {
// Single asynchronous polling job, independent of ImGui and Scene objects.
// Focus and Play explicitly request a fresh integrity check. The worker only
// captures values; old-project results never enter the new project's queue.
class ScriptSourceMonitor {
public:
    struct Result {
        std::uint64_t scope = 0, request = 0, compilation = 0;
        ScriptSourceInventory sources;
        bool current = false;
        bool scanned = false;
        std::string error;
    };
    void configure(core::ProjectContext project, std::filesystem::path core) {
        if (cancel_) cancel_->store(true);
        if (job_.valid()) retired_.push_back(std::move(job_));
        project_ = std::move(project); core_ = std::move(core); ++scope_;
        observed_.clear(); due_ = {}; force_ = true; ready_ = false; requested_ = 0;
        error_.clear(); cancel_ = std::make_shared<std::atomic_bool>(false);
    }
    ~ScriptSourceMonitor() { close(); }
    void close() { if (cancel_) cancel_->store(true); ++scope_; ready_ = false; force_ = false; project_ = {}; }
    void request_check() { force_ = true; ready_ = false; ++requested_; }
    bool checking() const { return job_.valid() || force_; }
    bool current(const ScriptCompilationSnapshot& snapshot) const { return ready_ && validated_compilation_ == snapshot.compile_generation; }
    const std::string& error() const { return error_; }
    // Called on main thread; return only incremental events, never mutate Registry here.
    std::vector<ProjectAssetEvent> update(const ScriptCompilationSnapshot& snapshot) {
        using namespace std::chrono;
        std::erase_if(retired_, [](auto& f) {
            if (f.wait_for(0ms) != std::future_status::ready) return false;
            f.get(); return true;
        });
        std::vector<ProjectAssetEvent> changes;
        if (job_.valid() && job_.wait_for(0ms) == std::future_status::ready) {
            auto result = job_.get();
            if (result.scope == scope_) {
                if (!result.scanned) {
                    error_ = result.error; ready_ = false;
                } else {
                    changes = diff_script_sources(observed_, result.sources);
                    observed_ = std::move(result.sources);
                    ready_ = result.request == requested_ && result.compilation == snapshot.compile_generation && result.current;
                    validated_compilation_ = result.compilation;
                    error_ = result.error;
                    if (!changes.empty()) ready_ = false;
                }
                due_ = steady_clock::now() + 1s;
            }
        }
        if (!project_.project_uuid.empty() && !job_.valid() && (force_ || steady_clock::now() >= due_)) {
            const auto project = project_; const auto core = core_;
            const auto cancel = cancel_;
            const auto scope = scope_, request = requested_;
            force_ = false;
            job_ = std::async(std::launch::async, [project, core, scope, request, snapshot, cancel] {
                Result result; result.scope = scope; result.request = request; result.compilation = snapshot.compile_generation;
                try {
                    result.sources = collect_script_sources(project.assets_root, cancel.get());
                    result.scanned = true;
                    if (result.sources.empty() && !snapshot.available && !snapshot.latest_failed) result.current = true;
                    else if (snapshot.available && snapshot.project_uuid == project.project_uuid)
                        result.current = script_manifest_current(project.project_root, snapshot.manifest_path, core, result.sources, result.error, project.project_uuid);
                    else result.error = "Scripts have no current successful compilation.";
                } catch (const std::exception& e) { result.error = e.what(); }
                return result;
            });
        }
        return changes;
    }
private:
    core::ProjectContext project_;
    std::filesystem::path core_;
    std::shared_ptr<std::atomic_bool> cancel_;
    ScriptSourceInventory observed_;
    std::future<Result> job_;
    std::vector<std::future<Result>> retired_;
    std::uint64_t scope_ = 0, requested_ = 0, validated_compilation_ = 0;
    std::chrono::steady_clock::time_point due_{};
    bool force_ = false, ready_ = false;
    std::string error_;
};
}
