#pragma once

#include "ProjectLoader.h"

#include <filesystem>
#include <optional>
#include <string>

namespace sentwin::core {

enum class EditorProjectSource : uint8_t {
    None,
    CommandLine,
    RecentProject,
    DevelopmentCompatibility,
};

struct EditorStartupProjectRequest {
    std::optional<std::filesystem::path> command_line_project;
    std::optional<std::filesystem::path> recent_project;
    std::optional<std::filesystem::path> development_root;
    bool allow_development_compatibility = false;
};

struct EditorStartupProjectResult {
    EditorProjectSource source = EditorProjectSource::None;
    ProjectContext context;
    ProjectLoadResult loaded_project;
    ProjectLoadResult load_failure;
    std::string warning;
    std::string error;
    bool success = false;
};

class EditorStartupProjectSelector {
public:
    static EditorStartupProjectResult select(
        const EditorStartupProjectRequest& request);
};

class LastProjectStore {
public:
    static std::optional<std::filesystem::path> load(
        const std::filesystem::path& state_file,
        std::string* error = nullptr);
    static bool save(
        const std::filesystem::path& state_file,
        const std::filesystem::path& project_file,
        std::string* error = nullptr);
};

} // namespace sentwin::core
