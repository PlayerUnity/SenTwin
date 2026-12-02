#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace sentwin::core {

enum class BuildTarget : std::uint8_t { WindowsX64 };

struct BuildSceneEntry {
    std::string asset_uuid;
    // Diagnostic only: relative to ProjectRoot, including the Assets directory.
    // Resolution always uses asset_uuid in the current project's AssetRegistry.
    std::filesystem::path relative_path;
    bool enabled = true;
    bool operator==(const BuildSceneEntry&) const = default;
};

struct BuildSettings {
    static constexpr std::uint32_t kFormatVersion = 1;
    std::uint32_t format_version = kFormatVersion;
    std::string project_uuid;
    BuildTarget target = BuildTarget::WindowsX64;
    std::vector<BuildSceneEntry> scenes; // Build order is vector order.
    std::string startup_scene_uuid;
    std::string product_name = "SenTwin Application";
    std::uint32_t window_width = 1280;
    std::uint32_t window_height = 720;
    bool operator==(const BuildSettings&) const = default;
};

enum class BuildSettingsError : std::uint8_t {
    None, MissingFile, InvalidProject, ProjectMismatch, UnsupportedVersion,
    UnsupportedTarget, InvalidData, DuplicateSceneUuid, InvalidStartupScene,
    SceneMissing, SceneTypeMismatch, DamagedFile, IoError,
    ExistingFileInvalid,
};

struct BuildSettingsResult {
    BuildSettingsError error = BuildSettingsError::None;
    std::string message;
    std::filesystem::path file;
    std::string asset_uuid;
    [[nodiscard]] bool success() const { return error == BuildSettingsError::None; }
};

} // namespace sentwin::core
