#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace sentwin::core {

enum class ProjectDescriptorLoadError : uint8_t {
    None,
    FileOpenFailed,
    InvalidDocument,
    UnsupportedFormatVersion,
    InvalidProjectUuid,
    EngineVersionMismatch,
};

struct ProjectDescriptorLoadResult {
    ProjectDescriptorLoadError error = ProjectDescriptorLoadError::None;
    std::string message;
    std::string detail;
    bool success() const { return error == ProjectDescriptorLoadError::None; }
};

struct ProjectDescriptor {
    static constexpr uint32_t kCurrentFormatVersion = 1;

    uint32_t format_version = kCurrentFormatVersion;
    std::string engine_version;
    std::string project_name;
    std::string project_uuid;
    std::filesystem::path assets_directory = "Assets";
    std::filesystem::path library_directory = "Library";
    std::filesystem::path logs_directory = "Logs";
    std::filesystem::path temp_directory = "Temp";
    std::filesystem::path project_settings_directory = "ProjectSettings";
};

bool valid_project_uuid(std::string_view value);

class ProjectDescriptorSerializer {
public:
    static bool save(
        const std::filesystem::path& project_file,
        const ProjectDescriptor& descriptor,
        std::string* error = nullptr);
    static ProjectDescriptorLoadResult load_detailed(
        const std::filesystem::path& project_file,
        ProjectDescriptor& descriptor);
    static bool load(
        const std::filesystem::path& project_file,
        ProjectDescriptor& descriptor,
        std::string* error = nullptr);
};

} // namespace sentwin::core
