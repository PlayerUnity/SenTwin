#include "editor/ScriptCompileJob.h"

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
        (L"nexus-script-job-中文-" + std::to_wstring(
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
    const auto source = assets / L"玩家行为.cs";
    std::ofstream(source, std::ios::binary) <<
        "using Nexus.ScriptCore; public sealed class PlayerBehavior : ScriptBehavior {}";

    nexus::editor::ScriptCompileRequest request;
    request.project_uuid = "integration-project";
    request.project_generation = 17;
    request.compile_generation = 29;
    request.project_root = temporary.path;
    request.temp_root = temp;
    request.output_directory = output;
    request.script_core_assembly = NEXUS_TEST_SCRIPT_CORE;
    request.compiler_executable = NEXUS_TEST_SCRIPT_COMPILER;
    request.sources.push_back({"script-chinese", source});

    nexus::editor::ScriptCompileJob job;
    std::string error;
    require(job.start(request, &error), error);
    for (int attempt = 0; attempt < 3000 && !job.result_ready(); ++attempt)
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
        "Nexus.ScriptCompiler did not atomically publish all outputs");
    require(result->metrics.source_count == 1 &&
        result->metrics.output_bytes > 0 &&
        result->metrics.diagnostic_count == 0 &&
        result->metrics.compile_ms > 0.0,
        "ScriptCompileJob metrics are incomplete");
    std::cout << "ScriptCompileJob integration test passed\n";
    return 0;
}
