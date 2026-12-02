#pragma once

#include "EditorInstallation.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace sentwin::hub {

struct EditorManifest {
    uint32_t format_version = 0;
    std::string editor_id;
    std::string editor_version;
    EditorPlatform platform = EditorPlatform::Unknown;
    EditorArchitecture architecture = EditorArchitecture::Unknown;
    std::filesystem::path executable;
    std::string build_type;
    std::string build_commit;
    std::string minimum_hub_version;
    std::string dotnet_runtime_version;
    std::string script_api_version;
    std::vector<std::filesystem::path> required_directories;
    std::filesystem::path integrity_marker;
};

enum class EditorManifestLoadError : uint8_t {
    None,
    FileMissing,
    InvalidJson,
    UnsupportedFormatVersion,
    InvalidVersion,
    InvalidPlatform,
    InvalidArchitecture,
    InvalidExecutable,
    ExecutableOutsideInstallation,
    PlatformMismatch,
    ArchitectureMismatch,
};

struct EditorManifestLoadResult {
    EditorManifest manifest;
    EditorManifestLoadError error = EditorManifestLoadError::None;
    std::string message;
    std::filesystem::path manifest_file;
    std::filesystem::path resolved_executable;

    bool success() const noexcept { return error == EditorManifestLoadError::None; }
};

class EditorManifestLoader {
public:
    static EditorManifestLoadResult load(
        const std::filesystem::path& installation_root,
        EditorPlatform required_platform = EditorPlatform::Unknown,
        EditorArchitecture required_architecture = EditorArchitecture::Unknown);
};

} // namespace sentwin::hub
