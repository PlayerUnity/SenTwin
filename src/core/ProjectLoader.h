#pragma once

#include "ProjectContext.h"
#include "ProjectDescriptor.h"

#include <filesystem>
#include <string>

namespace sentwin::core {

enum class ProjectLoadError : uint8_t {
    None,
    ProjectFileMissing,
    ProjectFileInvalid,
    UnsupportedFormatVersion,
    InvalidProjectUuid,
    UnsafeProjectPath,
    RequiredDirectoryFailed,
    PermissionDenied,
    EngineVersionMismatch,
};

const char* project_load_error_name(ProjectLoadError error);

struct ProjectLoadResult {
    ProjectDescriptor descriptor;
    ProjectContext context;
    ProjectLoadError error = ProjectLoadError::None;
    std::string message;
    std::filesystem::path related_path;
    std::string underlying_error;
    bool success = false;
};

class ProjectLoader {
public:
    static ProjectLoadResult load(
        const std::filesystem::path& project_file);
    static ProjectLoadResult validate_read_only(
        const std::filesystem::path& project_file);
};

} // namespace sentwin::core
