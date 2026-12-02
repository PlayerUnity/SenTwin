#pragma once
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include "PlayerManifest.h"

namespace sentwin::player {
enum class PlayerStartupStatus {
    Success, InvalidArguments, InvalidRoot, ManifestMissing, InvalidManifest,
    VersionMismatch, DataMissing, ShaderMissing, DependencyMissing, InternalError,
    StartupSceneMissing, InvalidScene, InvalidAssetIndex, UserDataUnavailable, SceneUnavailable
};
struct PlayerStartupResult {
    PlayerStartupStatus status = PlayerStartupStatus::Success;
    std::string message;
    std::filesystem::path path;
    bool success() const noexcept { return status == PlayerStartupStatus::Success; }
};
struct PlayerCommandLine {
    bool help = false;
    bool version = false;
    std::filesystem::path build_output;
};
struct PlayerRuntimeContext {
    struct SceneEntry { std::string asset_uuid; std::string diagnostic_path; bool enabled = true; };
    std::filesystem::path executable;
    std::filesystem::path binary_root;
    std::filesystem::path content_root;
    std::filesystem::path manifest_path;
    std::filesystem::path data_root;
    std::filesystem::path shader_root;
    std::string product_name;
    unsigned window_width = 1280;
    unsigned window_height = 720;
    std::vector<std::filesystem::path> runtime_dependencies;
    bool scene_mode = false;
    std::string project_uuid;
    std::string startup_scene_uuid;
    std::vector<SceneEntry> scenes;
    std::string input_asset_uuid;
    std::string dotnet_runtime_version;
    std::string script_assembly_path;
    std::string script_manifest_path;
    unsigned long long script_generation = 1;
    std::optional<PlayerManifest> packaged_manifest;
};
PlayerStartupResult parse_player_command_line(std::span<const std::wstring> arguments, PlayerCommandLine& output);
// executable must be an OS-resolved absolute path. Never uses current_path().
PlayerStartupResult resolve_player_runtime_context(const std::filesystem::path& executable,
    const PlayerCommandLine& command_line, PlayerRuntimeContext& output);
std::filesystem::path player_executable_path();
std::string_view player_startup_status_name(PlayerStartupStatus status) noexcept;
} // namespace sentwin::player
