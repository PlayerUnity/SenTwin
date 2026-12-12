#pragma once
#include "../assets/registry/AssetRegistryEntry.h"
#include "../runtime/NativeManagedBridge.h"
#include <filesystem>
#include <stop_token>
#include <string_view>
#include <vector>

namespace sentwin::player {
inline constexpr std::uint32_t kPlayerManifestVersion = 2;
inline constexpr std::uint32_t kPlayerScriptApiVersion = SENTWIN_MANAGED_BRIDGE_ABI_VERSION;
enum class PlayerPackageStatus {
    Success, InvalidManifest, VersionMismatch, ScriptVersionMismatch, UnsafePath,
    MissingFile, IntegrityMismatch, InvalidDependencies, ScriptCompileFailed,
    ScriptStale, UnsupportedFormat, Cancelled, IoError, InternalError
};
struct PlayerPackageResult {
    PlayerPackageStatus status = PlayerPackageStatus::Success;
    std::string message;
    std::filesystem::path path;
    bool success() const noexcept { return status == PlayerPackageStatus::Success; }
};
struct PlayerFileRecord {
    std::filesystem::path relative_path; // Data relative, normalized UTF-8 on disk.
    std::uint64_t size = 0;
    std::string sha256;
};
enum class PlayerResourceStorage { Asset, Artifact, Builtin };
struct PlayerResourceRecord {
    std::string asset_uuid;
    assets::AssetType type = assets::AssetType::Unknown;
    PlayerResourceStorage storage = PlayerResourceStorage::Asset;
    std::filesystem::path relative_path; // Data relative, INCLUDING Artifacts/ for Artifact.
    std::uint32_t format_version = 0;
    std::vector<std::string> dependencies;
    std::string model_prefab_uuid;
    std::string model_generation;
};
struct PlayerManifestScene {
    std::string asset_uuid;
    std::filesystem::path relative_path; // Package diagnostic path, not source project path.
    bool enabled = true;
};
struct PlayerScriptPackage {
    bool enabled = false;
    std::string dotnet_runtime_version;
    std::filesystem::path assembly;
    std::filesystem::path manifest;
    std::uint64_t generation = 0;
};
struct PlayerManifest {
    std::uint32_t format_version = kPlayerManifestVersion;
    std::string engine_version;
    std::uint32_t script_api_version = kPlayerScriptApiVersion;
    std::string platform = "Windows";
    std::string architecture = "x64";
    std::string project_uuid;
    std::string product_name;
    std::uint32_t window_width = 1280, window_height = 720;
    std::vector<PlayerManifestScene> scenes;
    std::string startup_scene_uuid;
    std::string input_action_asset_uuid;
    std::vector<PlayerResourceRecord> resources;
    std::vector<PlayerFileRecord> files;
    PlayerScriptPackage scripts;
};
// Shared by the Builder and Player. No project/CWD/Editor fallback or format conversion.
bool safe_player_relative_path(const std::filesystem::path& path);
PlayerPackageResult resolve_player_data_path(const std::filesystem::path& root,
    const std::filesystem::path& relative, std::filesystem::path& output);
PlayerPackageResult player_file_sha256(const std::filesystem::path& path, std::string& output,
    std::stop_token cancellation = {});
PlayerPackageResult player_bytes_sha256(std::string_view bytes, std::string& output,
    std::stop_token cancellation = {});
PlayerPackageResult validate_player_manifest(const PlayerManifest& manifest);
PlayerPackageResult save_player_manifest(const std::filesystem::path& file, const PlayerManifest& manifest);
PlayerPackageResult load_player_manifest(const std::filesystem::path& file, PlayerManifest& output);
PlayerPackageResult verify_player_data(const PlayerManifest& manifest, const std::filesystem::path& data_root,
    std::stop_token cancellation = {});
} // namespace sentwin::player
