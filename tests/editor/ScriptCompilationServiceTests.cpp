#include "editor/ScriptCompilationService.h"
#include "core/Log.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <thread>

namespace {

using namespace std::chrono_literals;
using sentwin::editor::ScriptCompileJobState;
using sentwin::editor::ScriptCompilationService;

struct TemporaryDirectory {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("sentwin-script-service-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    TemporaryDirectory() { std::filesystem::create_directories(path); }
    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::abort();
    }
}

sentwin::assets::AssetRegistry make_registry(
    const std::filesystem::path& assets_root) {
    sentwin::assets::AssetRegistry registry;
    const auto source = assets_root / L"脚本" / L"玩家.cs";
    std::filesystem::create_directories(source.parent_path());
    std::ofstream(source) << "public sealed class Player {}";
    sentwin::assets::AssetRegistryEntry entry;
    entry.handle.uuid = "script-player";
    entry.type = sentwin::assets::AssetType::CSharpScript;
    entry.relative_path = source.lexically_relative(assets_root);
    entry.file_size = std::filesystem::file_size(source);
    entry.last_write_time = std::filesystem::last_write_time(source);
    std::string error;
    require(registry.apply_created(entry, &error) ==
        sentwin::assets::AssetRegistrationResult::Added,
        "C# source registry setup failed");
    return registry;
}

void wait_until_settled(
    ScriptCompilationService& service,
    const sentwin::assets::AssetRegistry& registry) {
    for (int attempt = 0; attempt < 1000; ++attempt) {
        service.update(registry);
        const auto state = service.state();
        if (state == ScriptCompileJobState::Completed ||
            state == ScriptCompileJobState::Failed ||
            state == ScriptCompileJobState::Cancelled)
            return;
        std::this_thread::sleep_for(1ms);
    }
    require(false, "Script compilation did not settle");
}

} // namespace

int main() {
    TemporaryDirectory temporary;
    Log::init(temporary.path / "Logs", "ScriptCompilationServiceTests");
    const auto assets = temporary.path / "Assets";
    const auto library = temporary.path / "Library";
    const auto temp = temporary.path / "Temp";
    std::filesystem::create_directories(library / "ScriptAssemblies");
    std::filesystem::create_directories(temp);
    const auto registry = make_registry(assets);

    sentwin::core::ProjectContext project;
    project.project_uuid = "project-tests";
    project.project_root = temporary.path;
    project.assets_root = assets;
    project.library_root = library;
    project.temp_root = temp;
    sentwin::core::EditorRuntimeContext editor;
    editor.managed_assemblies_root = temporary.path / "Managed";
    editor.script_compiler_executable = temporary.path / "Tools" /
        "SenTwin.ScriptCompiler.exe";

    auto now = std::chrono::steady_clock::now();
    std::atomic_int runs{0};
    std::atomic_bool block{false};
    std::atomic_bool fail{false};
    std::atomic_uint64_t requested_generation{0};
    std::thread::id runner_thread;
    std::mutex runner_mutex;
    const auto runner = [&](const sentwin::editor::ScriptCompileRequest& request,
                            const sentwin::editor::ScriptCompileJob::CancellationToken& cancellation) {
        ++runs;
        requested_generation.store(request.compile_generation);
        {
            std::scoped_lock lock(runner_mutex);
            runner_thread = std::this_thread::get_id();
        }
        while (block.load() && !cancellation.cancelled())
            std::this_thread::sleep_for(1ms);
        sentwin::editor::ScriptCompileResult result;
        if (cancellation.cancelled()) {
            result.cancelled = true;
            return result;
        }
        if (fail.load()) {
            result.error = "C# Script compilation failed.";
            result.diagnostics.push_back({"script-player", request.sources[0].path,
                3, 7, "CS1002", "; expected", "Error"});
            return result;
        }
        std::filesystem::create_directories(request.output_directory);
        result.assembly_path = request.output_directory / "ProjectScripts.dll";
        result.pdb_path = request.output_directory / "ProjectScripts.pdb";
        result.manifest_path = request.output_directory / "ScriptManifest.json";
        std::ofstream(result.assembly_path, std::ios::binary) << "assembly";
        std::ofstream(result.pdb_path, std::ios::binary) << "pdb";
        std::ofstream(result.manifest_path, std::ios::binary) << "{}";
        result.success = true;
        return result;
    };

    int publications = 0;
    ScriptCompilationService service(runner, [&] { return now; });
    service.configure(editor, project, 41,
        [&](const sentwin::editor::ScriptCompileResult& result, std::string*) {
            ++publications;
            return result.project_uuid == project.project_uuid &&
                result.project_generation == 41 &&
                result.compile_generation != 0;
        });

    const auto source = assets / L"脚本" / L"玩家.cs";
    service.notify_asset_event({ProjectAssetEventType::Modified, source});
    service.update(registry);
    require(runs.load() == 0 &&
        service.state() == ScriptCompileJobState::Queued,
        "Debounce must keep compilation queued");
    now += 200ms;
    service.notify_asset_event({ProjectAssetEventType::Modified, source});
    now += 349ms;
    service.update(registry);
    require(runs.load() == 0, "Repeated save must reset debounce");
    now += 1ms;
    service.update(registry);
    wait_until_settled(service, registry);
    require(runs.load() == 1 && publications == 1,
        "Debounced changes must publish exactly one compilation");
    require(runner_thread != std::this_thread::get_id(),
        "Compiler runner must execute on a background thread");
    require(service.metrics().source_count == 1 &&
        service.metrics().output_bytes == 13 &&
        service.metrics().diagnostic_count == 0,
        "Compilation metrics were not retained");
    const auto completed_task = service.task_view();
    require(completed_task &&
        completed_task->task_type == sentwin::editor::EditorTaskType::ScriptCompilation &&
        completed_task->state == sentwin::editor::EditorTaskState::Completed,
        "Background Tasks view did not expose completion");

    block.store(true);
    service.notify_asset_event({ProjectAssetEventType::Modified, source});
    now += 350ms;
    service.update(registry);
    for (int attempt = 0; attempt < 100 && runs.load() != 2; ++attempt)
        std::this_thread::sleep_for(1ms);
    require(runs.load() == 2, "Second compilation did not start");
    service.notify_asset_event({ProjectAssetEventType::Modified, source});
    block.store(false);
    now += 350ms;
    wait_until_settled(service, registry);
    if (service.state() == ScriptCompileJobState::Cancelled) {
        service.update(registry);
        wait_until_settled(service, registry);
    }
    require(runs.load() == 3 && publications == 2,
        "Superseded compilation result must be rejected before publication");

    block.store(true);
    service.notify_asset_event({ProjectAssetEventType::Modified, source});
    now += 350ms;
    service.update(registry);
    for (int attempt = 0; attempt < 100 && runs.load() != 4; ++attempt)
        std::this_thread::sleep_for(1ms);
    service.begin_project_close();
    const auto closing_task = service.task_view();
    require(closing_task &&
            closing_task->state ==
                sentwin::editor::EditorTaskState::CancelRequested &&
            closing_task->display_name.find("closing") != std::string::npos,
        "Project close was not visible in Background Tasks");
    block.store(false);
    std::string close_diagnostic;
    require(service.wait_for_close(2s, &close_diagnostic),
        "Project close did not drain the cancelled compiler safely");
    require(publications == 2,
        "Project close must reject an in-flight compilation result");

    fail.store(true);
    service.configure(editor, project, 42,
        [&](const sentwin::editor::ScriptCompileResult&, std::string*) {
            ++publications;
            return true;
        });
    service.notify_asset_event({ProjectAssetEventType::Modified, source});
    now += 350ms;
    wait_until_settled(service, registry);
    require(service.state() == ScriptCompileJobState::Failed &&
        service.diagnostics().size() == 1 && publications == 2 &&
        service.script_diagnostics().size() == 1 &&
        service.script_diagnostics().front().category ==
            sentwin::runtime::ScriptDiagnosticCategory::CompileError &&
        service.script_diagnostics().front().source.asset_uuid ==
            "script-player" &&
        service.script_diagnostics().front().source.line == 3 &&
        service.script_diagnostics().front().source.column == 7 &&
        service.script_diagnostics().front().source.error_code == "CS1002",
        "Failed compilation must update diagnostics without publishing an artifact");

    fail.store(false);
    std::ofstream(library / "ScriptAssemblies" / "ScriptManifest.json",
        std::ios::binary | std::ios::trunc) << R"({"generation":5})";
    service.configure(editor, project, 43,
        [&](const sentwin::editor::ScriptCompileResult&, std::string*) {
            ++publications;
            return true;
        });
    const int runs_before_initial_request = runs.load();
    service.request_compile();
    require(service.state() == ScriptCompileJobState::Queued,
        "An existing project Script did not queue its initial compilation");
    now += 350ms;
    wait_until_settled(service, registry);
    require(runs.load() == runs_before_initial_request + 1 &&
            service.state() == ScriptCompileJobState::Completed &&
            requested_generation.load() == 6,
        "Initial project Script compilation did not complete");

    const auto old_published = service.script_compilation_snapshot().compile_generation;
    const int old_publications = publications;
    service.set_runtime_active(true);
    service.request_compile(); now += 350ms;
    for (int i = 0; i < 1000 && !service.waiting_for_stop(); ++i) {
        service.update(registry); std::this_thread::sleep_for(1ms);
    }
    require(service.waiting_for_stop() && publications == old_publications &&
        service.script_compilation_snapshot().compile_generation == old_published &&
        service.task_view()->state == sentwin::editor::EditorTaskState::Waiting && !service.task_view()->progress_known,
        "Play compilation overwrote active catalog or showed fake progress");
    service.set_runtime_active(false);
    service.update(registry);
    require(!service.waiting_for_stop() && publications == old_publications + 1 &&
        service.script_compilation_snapshot().compile_generation > old_published,
        "Stop did not safely apply the deferred compilation");
    const int before_events = runs.load();
    service.set_source_events_pending(true);
    service.request_compile(); now += 350ms; service.update(registry);
    require(runs.load() == before_events, "Compiler raced pending registry/source events");
    service.set_source_events_pending(false); wait_until_settled(service, registry);
    require(runs.load() == before_events + 1, "Compiler did not resume after source commit");
    Log::shutdown();
    std::cout << "ScriptCompilationService tests passed\n";
    return 0;
}
