#pragma once
#include "../core/FrameDiagnosticsTasks.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace sentwin::editor {

enum class ScriptCompileJobState : std::uint8_t {
    Idle,
    Queued,
    CollectingSources,
    Compiling,
    Publishing,
    Completed,
    Failed,
    Cancelled,
};

const char* script_compile_job_state_name(ScriptCompileJobState state);

struct ScriptCompileSource {
    std::string asset_uuid;
    std::filesystem::path path;
};

struct ScriptCompileRequest {
    std::string project_uuid;
    std::uint64_t project_generation = 0;
    std::uint64_t compile_generation = 0;
    std::filesystem::path project_root;
    std::filesystem::path temp_root;
    std::filesystem::path output_directory;
    std::filesystem::path previous_manifest;
    std::filesystem::path script_core_assembly;
    std::filesystem::path compiler_executable;
    std::string build_configuration = "Debug";
    std::vector<ScriptCompileSource> sources;
    std::filesystem::path dotnet_root; // Child-only runtime lookup for the private compiler apphost.
};

struct ScriptCompileDiagnostic {
    std::string asset_uuid;
    std::filesystem::path path;
    int line = 0;
    int column = 0;
    std::string error_code;
    std::string message;
    std::string severity;
};

struct ScriptCompileMetrics {
    double compile_ms = 0.0;
    std::uint64_t source_count = 0;
    std::uint64_t output_bytes = 0;
    std::uint64_t diagnostic_count = 0;
};

struct ScriptCompileResult {
    std::string project_uuid;
    std::uint64_t project_generation = 0;
    std::uint64_t compile_generation = 0;
    std::filesystem::path assembly_path;
    std::filesystem::path pdb_path;
    std::filesystem::path manifest_path;
    std::vector<ScriptCompileDiagnostic> diagnostics;
    ScriptCompileMetrics metrics;
    std::string error;
    bool success = false;
    bool cancelled = false;
    bool sources_changed = false;
};

class ScriptCompileJob {
    struct Control;
public:
    struct CancellationToken {
        bool cancelled() const;

    private:
        friend class ScriptCompileJob;
        explicit CancellationToken(std::shared_ptr<Control> control)
            : control_(std::move(control)) {}
        std::shared_ptr<Control> control_;
    };
    using Runner = std::function<ScriptCompileResult(
        const ScriptCompileRequest&, const CancellationToken&)>;

    explicit ScriptCompileJob(Runner runner = {});
    ~ScriptCompileJob();
    ScriptCompileJob(const ScriptCompileJob&) = delete;
    ScriptCompileJob& operator=(const ScriptCompileJob&) = delete;

    bool start(ScriptCompileRequest request, std::string* error = nullptr);
    void request_cancel();
    ScriptCompileJobState state() const;
    bool busy() const;
    bool result_ready() const;
    std::optional<ScriptCompileResult> take_result();

private:
    struct Control {
        core::diagnostics::TaskTrace diagnostics;
        std::atomic<ScriptCompileJobState> state{ScriptCompileJobState::Idle};
        std::atomic_bool cancel_requested{false};
        std::mutex process_mutex;
        void* process_handle = nullptr;
        int process_id = 0; // POSIX child, guarded by process_mutex until reaped.
    };

    static ScriptCompileResult run(
        std::shared_ptr<Control> control,
        ScriptCompileRequest request,
        Runner runner);
    static ScriptCompileResult run_process(
        const ScriptCompileRequest& request,
        const CancellationToken& cancellation);

    Runner runner_;
    std::shared_ptr<Control> control_;
    std::future<ScriptCompileResult> future_;
};

} // namespace sentwin::editor
