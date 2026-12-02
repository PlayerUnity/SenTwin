#include "editor/ScriptCompileJob.h"
#include "editor/ScriptCreationModel.h"
#include "editor/ScriptSourceState.h"
#include "core/Utf8Path.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

namespace {

using namespace std::chrono_literals;

void require(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::abort();
    }
}

struct TemporaryDirectory {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        sentwin::core::path_from_utf8("sentwin-script-job-中文-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    TemporaryDirectory() { std::filesystem::create_directories(path); }
    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

} // namespace

int main() {
    TemporaryDirectory temporary;
    const auto assets = temporary.path / "Assets";
    const auto temp = temporary.path / "Temp";
    const auto output = temporary.path / "Library" / "ScriptAssemblies";
    std::filesystem::create_directories(assets);
    std::filesystem::create_directories(temp);
    const auto source = assets / sentwin::core::path_from_utf8("玩家行为.cs");
    std::ofstream(source, std::ios::binary) <<
        "using SenTwin.ScriptCore; public sealed class PlayerBehavior : ScriptBehavior {}";
    const auto generated = assets / "Rotate.cs";
    std::ofstream(generated, std::ios::binary) << sentwin::editor::script_creation_source(
        "Rotate", "script.3916f195-4a95-49e0-99c1-ab135f168970");
    auto source_meta = source; source_meta += ".meta";
    auto generated_meta = generated; generated_meta += ".meta";
    std::ofstream(source_meta) << R"({"uuid":"script-chinese","assetType":"CSharpScript","version":1})";
    std::ofstream(generated_meta) << R"({"uuid":"script-generated","assetType":"CSharpScript","version":1})";

    sentwin::editor::ScriptCompileRequest request;
    request.project_uuid = "integration-project";
    request.project_generation = 17;
    request.compile_generation = 29;
    request.project_root = temporary.path;
    request.temp_root = temp;
    request.output_directory = output;
    request.script_core_assembly = SENTWIN_TEST_SCRIPT_CORE;
    request.compiler_executable = SENTWIN_TEST_SCRIPT_COMPILER;
#ifdef SENTWIN_TEST_DOTNET_ROOT
    request.dotnet_root = SENTWIN_TEST_DOTNET_ROOT;
#endif
    request.sources.push_back({"script-chinese", source});
    request.sources.push_back({"script-generated", generated});

    sentwin::editor::ScriptCompileJob job;
    std::string error;
    require(job.start(request, &error), error);
    for (int attempt = 0; attempt < 10000 && !job.result_ready(); ++attempt)
        std::this_thread::sleep_for(1ms);
    auto result = job.take_result();
    require(result.has_value(), "Native ScriptCompileJob timed out");
    require(result->success, result->error);
    require(result->project_uuid == request.project_uuid &&
        result->project_generation == request.project_generation &&
        result->compile_generation == request.compile_generation,
        "ScriptCompileJob lost request identity");
    require(std::filesystem::is_regular_file(result->assembly_path) &&
        std::filesystem::is_regular_file(result->pdb_path) &&
        std::filesystem::is_regular_file(result->manifest_path),
        "SenTwin.ScriptCompiler did not atomically publish all outputs");
    require(result->metrics.source_count == 2 &&
        result->metrics.output_bytes > 0 &&
        result->metrics.diagnostic_count == 0 &&
        result->metrics.compile_ms > 0.0,
        "ScriptCompileJob metrics are incomplete");
    const auto old_dll_hash = sentwin::editor::script_file_sha256(result->assembly_path);
    const auto old_manifest = result->manifest_path;
    request.compile_generation = 30;
    request.output_directory = output / "Generations" / "30-isolated-test";
    request.previous_manifest = old_manifest;
    std::ofstream(generated) << sentwin::editor::script_creation_source(
        "Rotate", "script.3916f195-4a95-49e0-99c1-ab135f168970") << "\n// saved externally\n";
    require(job.start(request, &error), error);
    for (int attempt = 0; attempt < 10000 && !job.result_ready(); ++attempt) std::this_thread::sleep_for(1ms);
    auto newer = job.take_result();
    require(newer && newer->success, newer ? newer->error : "Isolated generation compilation timed out");
    require(newer->assembly_path.parent_path() == request.output_directory &&
        sentwin::editor::script_file_sha256(output / "ProjectScripts.dll") == old_dll_hash,
        "New generation overwrote a potentially loaded DLL");
    const auto latest_sources = sentwin::editor::collect_script_sources(assets);
    require(!sentwin::editor::script_manifest_current(temporary.path, old_manifest,
        request.script_core_assembly, latest_sources, error, request.project_uuid),
        "Old DLL manifest accepted modified source");
    require(sentwin::editor::script_manifest_current(temporary.path, newer->manifest_path,
        request.script_core_assembly, latest_sources, error, request.project_uuid), error);
    request.compile_generation = 31;
    request.output_directory = output / "Generations" / "31-invalid-test";
    std::ofstream(generated) << "invalid C# syntax !!!";
    require(job.start(request, &error), error);
    for (int attempt = 0; attempt < 10000 && !job.result_ready(); ++attempt) std::this_thread::sleep_for(1ms);
    const auto failed = job.take_result();
    require(failed && !failed->success && !failed->diagnostics.empty() &&
        sentwin::editor::script_file_sha256(output / "ProjectScripts.dll") == old_dll_hash,
        "Syntax error replaced the last successful DLL or lost diagnostics");
    auto sidecar = source; sidecar += ".meta";
    std::ofstream(sidecar) << R"({"uuid":"script-chinese"})";
    const auto before_move = sentwin::editor::collect_script_sources(assets);
    const auto moved = assets / sentwin::core::path_from_utf8("重命名 玩家.cs");
    std::filesystem::rename(source, moved);
    const auto after_move = sentwin::editor::collect_script_sources(assets);
    const auto changes = sentwin::editor::diff_script_sources(before_move, after_move);
    bool preserved_identity = false;
    for (const auto& change : changes)
        preserved_identity |= change.type == ProjectAssetEventType::Moved &&
            change.path == source && change.destination == moved && change.guid_hint == "script-chinese";
    require(preserved_identity, "Renaming a script without its sidecar lost filesystem identity");
    std::cout << "ScriptCompileJob integration test passed\n";
    return 0;
}
