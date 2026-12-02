#include "ScriptCompilationService.h"

#include "../core/Log.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <thread>

namespace {

std::string lower_extension(const std::filesystem::path& path) {
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
    return extension;
}

bool csharp_or_meta(const std::filesystem::path& path) {
    if (lower_extension(path) == ".cs") return true;
    if (lower_extension(path) != ".meta") return false;
    std::filesystem::path owner = path;
    owner.replace_extension();
    return lower_extension(owner) == ".cs";
}

std::uint64_t next_published_generation(
    const sentwin::core::ProjectContext& project_context) noexcept {
    try {
        const auto manifest_path = project_context.library_root /
            "ScriptAssemblies" / "ScriptManifest.json";
        std::ifstream stream(manifest_path, std::ios::binary);
        std::uint64_t published = 0;
        if (stream) {
            const auto manifest = nlohmann::json::parse(stream);
            published = manifest.value("generation", std::uint64_t{0});
        }
        const auto generations = project_context.library_root / "ScriptAssemblies" / "Generations";
        if (std::filesystem::exists(generations))
            for (const auto& entry : std::filesystem::directory_iterator(generations)) {
                const auto name = entry.path().filename().string();
                const auto separator = name.find('-');
                if (separator != std::string::npos) {
                    try { published = std::max(published, static_cast<std::uint64_t>(std::stoull(name.substr(0, separator)))); }
                    catch (...) {}
                }
            }
        return published == std::numeric_limits<std::uint64_t>::max()
            ? published : published + 1;
    } catch (...) {
        // A corrupt manifest is diagnosed by the compiler/publisher. It must
        // not prevent the project from opening or source collection starting.
        return 1;
    }
}

} // namespace

namespace sentwin::editor {

ScriptCompilationService::ScriptCompilationService(
    ScriptCompileJob::Runner runner,
    Clock clock)
    : clock_(clock ? std::move(clock) : [] {
          return std::chrono::steady_clock::now();
      }),
      job_(std::move(runner)) {}

ScriptCompilationService::~ScriptCompilationService() {
    begin_project_close();
}

void ScriptCompilationService::configure(
    const sentwin::core::EditorRuntimeContext& editor_context,
    const sentwin::core::ProjectContext& project_context,
    std::uint64_t project_generation,
    ArtifactPublisher artifact_publisher) {
    if (job_.busy()) job_.request_cancel();
    active_obsolete_ = true;
    editor_context_ = editor_context;
    project_context_ = project_context;
    project_generation_ = project_generation;
    artifact_publisher_ = std::move(artifact_publisher);
    // Compile generations belong to the project output, not to an Editor
    // process. Continue after the last atomically published manifest so
    // reopening a project cannot submit a stale generation.
    next_compile_generation_ = next_published_generation(project_context);
    active_compile_generation_ = 0;
    configured_ = !project_context.project_uuid.empty() &&
        project_generation != 0;
    closing_ = false;
    close_timed_out_ = false;
    pending_ = false;
    deferred_result_.reset(); runtime_active_ = false; source_events_pending_ = false;
    diagnostics_.clear();
    script_diagnostics_.clear();
    metrics_ = {};
    last_error_.clear();
    visible_state_ = ScriptCompileJobState::Idle;
    {
        std::scoped_lock lock(snapshot_mutex_);
        published_snapshot_ = {};
        published_snapshot_.project_uuid = project_context.project_uuid;
        published_snapshot_.project_generation = project_generation;
    }
}

void ScriptCompilationService::begin_project_close() {
    deferred_result_.reset();
    closing_ = true;
    configured_ = false;
    pending_ = false;
    active_obsolete_ = true;
    job_.request_cancel();
}

bool ScriptCompilationService::wait_for_close(
    std::chrono::milliseconds timeout,
    std::string* diagnostic) noexcept {
    begin_project_close();
    const auto deadline = std::chrono::steady_clock::now() +
        std::max(timeout, std::chrono::milliseconds::zero());
    while (job_.busy()) {
        if (auto result = job_.take_result()) {
            visible_state_ = ScriptCompileJobState::Cancelled;
            break;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            close_timed_out_ = true;
            last_error_ =
                "Timed out waiting for the C# Script compiler process; ProjectContext remains retained";
            if (diagnostic) *diagnostic = last_error_;
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    close_timed_out_ = false;
    visible_state_ = ScriptCompileJobState::Cancelled;
    return true;
}

bool ScriptCompilationService::affects_csharp(
    const ProjectAssetEvent& event) {
    switch (event.type) {
    case ProjectAssetEventType::Created:
    case ProjectAssetEventType::Modified:
    case ProjectAssetEventType::Deleted:
    case ProjectAssetEventType::Moved:
    case ProjectAssetEventType::MetaDeleted:
        return csharp_or_meta(event.path) ||
            csharp_or_meta(event.destination);
    default:
        return false;
    }
}

void ScriptCompilationService::notify_asset_event(
    const ProjectAssetEvent& event) {
    if (!configured_ || closing_ || !affects_csharp(event)) return;
    request_compile();
}

void ScriptCompilationService::request_compile() {
    if (!configured_ || closing_) return;
    pending_ = true;
    deferred_result_.reset();
    ready_at_ = clock_() + kDebounce;
    if (job_.busy()) {
        active_obsolete_ = true;
        job_.request_cancel();
    }
    visible_state_ = ScriptCompileJobState::Queued;
}

void ScriptCompilationService::update(
    const sentwin::assets::AssetRegistry& source_registry) {
    if (auto result = job_.take_result()) finish(std::move(*result));
    if (!runtime_active_ && deferred_result_ && !source_events_pending_) {
        auto result = std::move(*deferred_result_); deferred_result_.reset();
        finish(std::move(result));
    }
    if (!configured_ || closing_ || !pending_ || job_.busy() ||
        source_events_pending_ || clock_() < ready_at_)
        return;
    start_pending(source_registry);
}

void ScriptCompilationService::start_pending(
    const sentwin::assets::AssetRegistry& source_registry) {
    visible_state_ = ScriptCompileJobState::CollectingSources;
    ScriptCompileRequest request;
    request.project_uuid = project_context_.project_uuid;
    request.project_generation = project_generation_;
    request.compile_generation = next_compile_generation_++;
    request.project_root = project_context_.project_root;
    request.temp_root = project_context_.temp_root;
    request.output_directory = project_context_.library_root / "ScriptAssemblies" / "Generations" /
        (std::to_string(request.compile_generation) + "-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    request.script_core_assembly =
        editor_context_.managed_assemblies_root / "SenTwin.ScriptCore.dll";
    request.previous_manifest = script_compilation_snapshot().manifest_path;
    request.compiler_executable = editor_context_.script_compiler_executable;
    request.dotnet_root = editor_context_.dotnet_root;
#ifdef NDEBUG
    request.build_configuration = "Release";
#else
    request.build_configuration = "Debug";
#endif
    for (const auto& entry : source_registry.entries()) {
        if (entry.type != sentwin::assets::AssetType::CSharpScript ||
            entry.missing)
            continue;
        request.sources.push_back({
            entry.handle.uuid,
            (project_context_.assets_root / entry.relative_path).lexically_normal()});
    }
    std::sort(request.sources.begin(), request.sources.end(),
        [](const auto& left, const auto& right) {
            return left.path.generic_string() < right.path.generic_string();
        });
    active_compile_generation_ = request.compile_generation;
    active_obsolete_ = false;
    pending_ = false;
    started_at_ = clock_();
    std::string error;
    if (!job_.start(std::move(request), &error)) {
        visible_state_ = ScriptCompileJobState::Failed;
        last_error_ = error;
        { std::scoped_lock lock(snapshot_mutex_); published_snapshot_.latest_failed = true; published_snapshot_.latest_diagnostic = error; }
        SENTWIN_ERROR("C# Script compilation could not be queued: {}", error);
        return;
    }
    visible_state_ = ScriptCompileJobState::Queued;
    SENTWIN_TRACE(
        "C# Script compilation queued ProjectUuid='{}' ProjectGeneration={} CompileGeneration={}",
        project_context_.project_uuid, project_generation_,
        active_compile_generation_);
}

bool ScriptCompilationService::current_result(
    const ScriptCompileResult& result) const {
    return configured_ && !closing_ && !active_obsolete_ &&
        result.project_uuid == project_context_.project_uuid &&
        result.project_generation == project_generation_ &&
        result.compile_generation == active_compile_generation_;
}

void ScriptCompilationService::finish(ScriptCompileResult result) {
    if (!current_result(result)) {
        SENTWIN_TRACE(
            "Discarded stale C# Script compilation ProjectUuid='{}' ProjectGeneration={} CompileGeneration={}",
            result.project_uuid, result.project_generation,
            result.compile_generation);
        if (!pending_) visible_state_ = ScriptCompileJobState::Cancelled;
        return;
    }
    metrics_ = result.metrics;
    diagnostics_ = result.diagnostics;
    script_diagnostics_.clear();
    script_diagnostics_.reserve(diagnostics_.size());
    for (const auto& compiler : diagnostics_) {
        sentwin::runtime::ScriptDiagnostic diagnostic;
        diagnostic.category =
            sentwin::runtime::ScriptDiagnosticCategory::CompileError;
        diagnostic.severity = compiler.severity == "Warning"
            ? sentwin::runtime::ScriptDiagnosticSeverity::Warning
            : sentwin::runtime::ScriptDiagnosticSeverity::Error;
        diagnostic.summary = compiler.message;
        diagnostic.detail = compiler.message;
        diagnostic.source.asset_uuid = compiler.asset_uuid;
        diagnostic.source.path = compiler.path;
        diagnostic.source.line = compiler.line > 0
            ? static_cast<std::uint32_t>(compiler.line) : 0;
        diagnostic.source.column = compiler.column > 0
            ? static_cast<std::uint32_t>(compiler.column) : 0;
        diagnostic.source.error_code = compiler.error_code;
        diagnostic.generation = result.compile_generation;
        script_diagnostics_.push_back(std::move(diagnostic));
    }
    if (result.cancelled) {
        sentwin::runtime::ScriptDiagnostic diagnostic;
        diagnostic.category =
            sentwin::runtime::ScriptDiagnosticCategory::Cancelled;
        diagnostic.severity = sentwin::runtime::ScriptDiagnosticSeverity::Info;
        diagnostic.summary = "C# Script compilation was cancelled";
        diagnostic.detail = result.error;
        diagnostic.generation = result.compile_generation;
        script_diagnostics_.push_back(std::move(diagnostic));
        visible_state_ = ScriptCompileJobState::Cancelled;
        last_error_.clear();
        return;
    }
    if (!result.success) {
        if (result.sources_changed) {
            SENTWIN_TRACE("Discarded script output whose source content changed during compilation");
            // The source monitor/queued events schedule the latest version.
            // Do not spin compiling an unregistered/missing-metadata source.
        }
        visible_state_ = ScriptCompileJobState::Failed;
        last_error_ = result.error.empty()
            ? "C# Script compilation failed"
            : result.error;
        {
            std::scoped_lock lock(snapshot_mutex_);
            published_snapshot_.latest_failed = true;
            published_snapshot_.latest_diagnostic = last_error_;
        }
        SENTWIN_ERROR(
            "C# Script compilation failed: {} diagnostic(s). See Trace log for details. {}",
            diagnostics_.size(), last_error_);
        for (const auto& diagnostic : diagnostics_) {
            SENTWIN_TRACE(
                "C# diagnostic AssetUuid='{}' Path='{}' Line={} Column={} Code='{}' Severity='{}' Message='{}'",
                diagnostic.asset_uuid, diagnostic.path.string(),
                diagnostic.line, diagnostic.column, diagnostic.error_code,
                diagnostic.severity, diagnostic.message);
        }
        if (diagnostics_.empty())
            SENTWIN_TRACE("C# Script compilation failure detail: {}", last_error_);
        return;
    }
    visible_state_ = ScriptCompileJobState::Publishing;
    if (runtime_active_) {
        deferred_result_ = std::move(result);
        SENTWIN_INFO("C# Script compilation completed; waiting for Stop before applying.");
        return;
    }
    std::string publish_error;
    if (!artifact_publisher_ ||
        !artifact_publisher_(result, &publish_error)) {
        visible_state_ = ScriptCompileJobState::Failed;
        last_error_ = publish_error.empty()
            ? "Cannot update Script assembly ArtifactRegistry entry"
            : publish_error;
        SENTWIN_ERROR("C# Script compilation publication failed: {}", last_error_);
        { std::scoped_lock lock(snapshot_mutex_);
          published_snapshot_.latest_failed = true; published_snapshot_.latest_diagnostic = last_error_; }
        return;
    }
    diagnostics_.clear();
    script_diagnostics_.clear();
    last_error_.clear();
    visible_state_ = ScriptCompileJobState::Completed;
    {
        std::scoped_lock lock(snapshot_mutex_);
        published_snapshot_.project_uuid = result.project_uuid;
        published_snapshot_.project_generation = result.project_generation;
        published_snapshot_.compile_generation = result.compile_generation;
        published_snapshot_.assembly_path = result.assembly_path;
        published_snapshot_.manifest_path = result.manifest_path;
        published_snapshot_.latest_diagnostic.clear();
        published_snapshot_.available = true;
        published_snapshot_.latest_failed = false;
    }
    SENTWIN_INFO(
        "C# Script compilation completed: CompileMs={:.2f} SourceCount={} OutputBytes={} DiagnosticCount={}",
        metrics_.compile_ms, metrics_.source_count, metrics_.output_bytes,
        metrics_.diagnostic_count);
}

void ScriptCompilationService::request_cancel() {
    pending_ = false;
    deferred_result_.reset();
    active_obsolete_ = true;
    job_.request_cancel();
    visible_state_ = ScriptCompileJobState::Cancelled;
}

ScriptCompileJobState ScriptCompilationService::state() const {
    if (job_.busy()) {
        const auto state = job_.state();
        // The worker publishes its terminal state before the future is
        // necessarily consumable. Keep the service active until update() has
        // taken that result, so callers cannot observe a false settled state.
        if (state == ScriptCompileJobState::Completed ||
            state == ScriptCompileJobState::Failed ||
            state == ScriptCompileJobState::Cancelled)
            return ScriptCompileJobState::Compiling;
        return state;
    }
    return visible_state_;
}

std::optional<EditorTaskViewModel>
ScriptCompilationService::task_view() const {
    const ScriptCompileJobState current = state();
    if (current == ScriptCompileJobState::Idle) return std::nullopt;
    EditorTaskState task_state = EditorTaskState::Running;
    float progress = 0.0f;
    if (closing_ && job_.busy()) {
        task_state = EditorTaskState::CancelRequested;
        progress = 0.95f;
    } else switch (current) {
    case ScriptCompileJobState::Queued:
        task_state = EditorTaskState::Queued; progress = 0.05f; break;
    case ScriptCompileJobState::CollectingSources: progress = 0.15f; break;
    case ScriptCompileJobState::Compiling: progress = 0.55f; break;
    case ScriptCompileJobState::Publishing: progress = 0.9f; break;
    case ScriptCompileJobState::Completed:
        task_state = EditorTaskState::Completed; progress = 1.0f; break;
    case ScriptCompileJobState::Failed:
        task_state = EditorTaskState::Failed; progress = 1.0f; break;
    case ScriptCompileJobState::Cancelled:
        task_state = EditorTaskState::Cancelled; progress = 1.0f; break;
    case ScriptCompileJobState::Idle: return std::nullopt;
    }
    std::ostringstream name;
    name << "Project C# Scripts";
    if (deferred_result_) { name << " - waiting for Stop"; task_state = EditorTaskState::Waiting; }
    if (closing_) name << " (closing)";
    if (metrics_.source_count != 0 || current == ScriptCompileJobState::Completed)
        name << " (" << metrics_.source_count << " sources, "
             << std::fixed << std::setprecision(1) << metrics_.compile_ms
             << " ms)";
    return EditorTaskViewModel{
        "project:script-compilation", EditorTaskType::ScriptCompilation,
        {}, name.str(), task_state, progress,
        started_at_ == std::chrono::steady_clock::time_point{}
            ? 0.0
            : std::chrono::duration<double>(clock_() - started_at_).count(),
        last_error_, job_.busy(), !editor_task_active(task_state)};
}

ScriptCompilationSnapshot
ScriptCompilationService::script_compilation_snapshot() const {
    std::scoped_lock lock(snapshot_mutex_);
    return published_snapshot_;
}

} // namespace sentwin::editor
