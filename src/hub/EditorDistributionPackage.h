#pragma once

#include "EditorInstallation.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace nexus::hub {

struct PackageFileEntry {
    std::filesystem::path path;
    uint64_t size = 0;
    std::string sha256;
};

struct PackageManifest {
    uint32_t format_version = 0;
    std::string editor_version;
    EditorPlatform platform = EditorPlatform::Unknown;
    EditorArchitecture architecture = EditorArchitecture::Unknown;
    std::vector<PackageFileEntry> files;
};

enum class EditorPackageError : uint8_t {
    None,
    FileMissing,
    InvalidPackageName,
    ZipOpenFailed,
    UnsafeArchiveEntry,
    SymbolicLinkEntry,
    ManifestMissing,
    ManifestInvalid,
    PlatformMismatch,
    ArchitectureMismatch,
    FileListMismatch,
    FileSizeMismatch,
    FileHashMismatch,
    EditorManifestInvalid,
    VersionMismatch,
    VersionAlreadyInstalled,
    Cancelled,
    ExtractionFailed,
    PublishFailed,
};

struct EditorPackageResult {
    EditorPackageError error = EditorPackageError::None;
    std::string message;
    std::filesystem::path package_file;
    std::filesystem::path installation_root;
    PackageManifest manifest;
    bool success() const noexcept { return error == EditorPackageError::None; }
};

class EditorDistributionPackageService {
public:
    using CancelCheck = std::function<bool()>;

    static EditorPackageResult validate(
        const std::filesystem::path& package_file,
        EditorPlatform required_platform = EditorPlatform::Windows,
        EditorArchitecture required_architecture = EditorArchitecture::X64,
        CancelCheck cancelled = {});

    static EditorPackageResult install(
        const std::filesystem::path& package_file,
        const std::filesystem::path& editors_root,
        EditorPlatform required_platform = EditorPlatform::Windows,
        EditorArchitecture required_architecture = EditorArchitecture::X64,
        CancelCheck cancelled = {},
        std::string installation_directory_name = {});
};

} // namespace nexus::hub
