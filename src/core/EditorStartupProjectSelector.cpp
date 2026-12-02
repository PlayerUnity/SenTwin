#include "EditorStartupProjectSelector.h"

#include "Utf8Path.h"

#include <fstream>

namespace sentwin::core {

EditorStartupProjectResult EditorStartupProjectSelector::select(
    const EditorStartupProjectRequest& request) {
    EditorStartupProjectResult result;
    if (request.command_line_project) {
        const ProjectLoadResult loaded =
            ProjectLoader::load(*request.command_line_project);
        if (!loaded.success) {
            result.load_failure = loaded;
            result.error = "The explicitly requested Project could not be opened";
            return result;
        }
        result.source = EditorProjectSource::CommandLine;
        result.context = loaded.context;
        result.loaded_project = loaded;
        result.success = true;
        return result;
    }

    if (request.recent_project) {
        const ProjectLoadResult loaded = ProjectLoader::load(*request.recent_project);
        if (loaded.success) {
            result.source = EditorProjectSource::RecentProject;
            result.context = loaded.context;
            result.loaded_project = loaded;
            result.success = true;
            return result;
        }
        result.load_failure = loaded;
        result.warning = "The last opened Project is unavailable: " +
            path_to_utf8(*request.recent_project);
    }

    if (request.allow_development_compatibility && request.development_root) {
        result.source = EditorProjectSource::DevelopmentCompatibility;
        result.context = ProjectContext::legacy_development(
            *request.development_root);
        std::string context_error;
        if (!result.context.ensure_writable_directories(&context_error)) {
            result.error = "Cannot prepare Development Compatibility Project: " +
                context_error;
            return result;
        }
        result.success = true;
        return result;
    }

    result.error = result.warning.empty()
        ? "No SenTwin Project was specified and no valid recent Project exists"
        : result.warning;
    return result;
}

std::optional<std::filesystem::path> LastProjectStore::load(
    const std::filesystem::path& state_file,
    std::string* error) {
    std::ifstream stream(state_file, std::ios::binary);
    if (!stream) return std::nullopt;
    std::string value{
        std::istreambuf_iterator<char>(stream),
        std::istreambuf_iterator<char>()};
    while (!value.empty() && (value.back() == '\r' || value.back() == '\n'))
        value.pop_back();
    if (value.empty()) {
        if (error) *error = "Last Project record is empty";
        return std::nullopt;
    }
    return path_from_utf8(value);
}

bool LastProjectStore::save(
    const std::filesystem::path& state_file,
    const std::filesystem::path& project_file,
    std::string* error) {
    std::error_code filesystem_error;
    std::filesystem::create_directories(state_file.parent_path(), filesystem_error);
    if (filesystem_error) {
        if (error) *error = filesystem_error.message();
        return false;
    }
    const auto temporary = state_file.string() + ".tmp";
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        const std::string utf8 = path_to_utf8(project_file);
        stream.write(utf8.data(), static_cast<std::streamsize>(utf8.size()));
        if (!stream) {
            if (error) *error = "Cannot write last Project record";
            return false;
        }
    }
    std::filesystem::remove(state_file, filesystem_error);
    filesystem_error.clear();
    std::filesystem::rename(temporary, state_file, filesystem_error);
    if (filesystem_error) {
        if (error) *error = filesystem_error.message();
        std::filesystem::remove(temporary, filesystem_error);
        return false;
    }
    return true;
}

} // namespace sentwin::core
