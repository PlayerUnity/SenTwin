#pragma once
#include "PlayerDependencyCollector.h"
#include "../player/PlayerManifest.h"
#include "../runtime/ScriptAssemblyCatalog.h"
#include <functional>

namespace sentwin::build {
enum class PlayerDataBuildPhase { PreparingInputs, WritingOutput, ValidatingOutput };
struct PlayerRuntimeFileInput {
    std::filesystem::path source; // Explicit published runtime file, no directory scanning.
    std::filesystem::path data_relative_path;
};
struct PlayerDataBuildRequest {
    PlayerDependencyRequest dependency_request;
    PlayerDependencyReport dependencies;
    std::filesystem::path output_directory; // New directory, never overwrite an existing output.
    std::filesystem::path editor_installation_root;
    std::filesystem::path hub_installation_root;
    // Additional trusted installed runtime roots (development builds may stage
    // Player and private .NET outside the Editor executable directory).
    std::vector<std::filesystem::path> runtime_input_roots;
    std::vector<PlayerRuntimeFileInput> runtime_files;
    runtime::ScriptCompilationSnapshot scripts;
    bool script_compile_pending = false;
    std::uint64_t project_generation = 0;
    bool include_script_pdb = false;
    std::string dotnet_runtime_version;
    // Worker-only notification; callbacks must not access UI or live project objects.
    std::function<void(PlayerDataBuildPhase)> phase_changed;
};
struct PlayerDataBuildResult {
    player::PlayerPackageResult result;
    std::filesystem::path output_directory;
    player::PlayerManifest manifest;
    std::uint64_t copied_bytes = 0;
    bool success() const noexcept { return result.success(); }
};
class PlayerDataBuilder {
public:
    // Worker-only transactional data preparation. No exe/native DLL staging, compiler or UI.
    static PlayerDataBuildResult build(const PlayerDataBuildRequest& request, std::stop_token cancellation = {});
};
} // namespace sentwin::build
