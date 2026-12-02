#include "ProjectContext.h"

#include <fstream>
#include <chrono>

namespace sentwin::core {
namespace {

std::filesystem::path normalized_absolute(const std::filesystem::path& path) {
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    return (error ? path : absolute).lexically_normal();
}

bool ensure_directory(
    const std::filesystem::path& path,
    std::string* error) {
    std::error_code filesystem_error;
    std::filesystem::create_directories(path, filesystem_error);
    if (filesystem_error || !std::filesystem::is_directory(path)) {
        if (error) {
            *error = filesystem_error
                ? filesystem_error.message()
                : "Path is not a directory: " + path.string();
        }
        return false;
    }
    const auto probe = path /
        (".sentwin-write-probe-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) +
         ".tmp");
    {
        std::ofstream stream(probe, std::ios::binary | std::ios::trunc);
        if (!stream) {
            if (error) *error = "Directory is not writable: " + path.string();
            return false;
        }
        stream.put('\0');
        if (!stream) {
            if (error) *error = "Directory write probe failed: " + path.string();
            return false;
        }
    }
    std::filesystem::remove(probe, filesystem_error);
    if (filesystem_error) {
        if (error) *error = "Cannot remove directory write probe: " + path.string();
        return false;
    }
    return true;
}

} // namespace

ProjectContext ProjectContext::legacy_development(
    const std::filesystem::path& root,
    std::string name,
    std::string uuid) {
    ProjectContext result;
    result.project_root = normalized_absolute(root);
    result.project_file = result.project_root / "SenTwinProject.project";
    result.assets_root = result.project_root / "assets";
    result.library_root = result.project_root / "Library";
    result.logs_root = result.project_root / "logs";
    result.temp_root = result.project_root / "Temp";
    result.project_settings_root = result.project_root / "ProjectSettings";
    result.project_name = std::move(name);
    result.project_uuid = std::move(uuid);
    return result;
}

bool ProjectContext::valid(std::string* error) const {
    if (runtime_read_only) {
        if (!project_root.is_absolute() || project_uuid.empty() || project_name.empty() ||
            !assets_root.is_absolute() || !logs_root.is_absolute() || !temp_root.is_absolute() ||
            !packaged_artifact_root.is_absolute()) {
            if (error) *error = "Read-only Player data context is incomplete";
            return false;
        }
        for (const auto& path : {assets_root, packaged_artifact_root}) {
            const auto relative = path.lexically_normal().lexically_relative(project_root.lexically_normal());
            if (relative.empty() || *relative.begin() == "..") {
                if (error) *error = "Packaged data escapes Player Data root";
                return false;
            }
        }
        for (const auto& writable : {logs_root, temp_root}) {
            const auto relative = writable.lexically_normal().lexically_relative(project_root.lexically_normal());
            if (!relative.empty() && !relative.is_absolute() && *relative.begin() != "..") {
                if (error) *error = "Player writable paths must be outside Data";
                return false;
            }
        }
        return true;
    }
    if (project_file.empty() || project_root.empty() || assets_root.empty() || library_root.empty() ||
        logs_root.empty() || temp_root.empty() || project_settings_root.empty()) {
        if (error) *error = "Project paths are incomplete";
        return false;
    }
    if (project_name.empty() || project_uuid.empty()) {
        if (error) *error = "Project identity is incomplete";
        return false;
    }
    const auto root = project_root.lexically_normal();
    const auto project_file_relative =
        project_file.lexically_normal().lexically_relative(root);
    if (project_file_relative.empty() ||
        *project_file_relative.begin() == "..") {
        if (error) *error = "ProjectFile escapes ProjectRoot: " + project_file.string();
        return false;
    }
    for (const auto& path : {assets_root, library_root, logs_root, temp_root,
                              project_settings_root}) {
        const auto relative = path.lexically_normal().lexically_relative(root);
        if (relative.empty() || *relative.begin() == "..") {
            if (error) *error = "Project path escapes ProjectRoot: " + path.string();
            return false;
        }
    }
    return true;
}

bool ProjectContext::ensure_writable_directories(std::string* error) const {
    if (runtime_read_only) {
        if (error) *error = "Player data is read-only; project directory creation is prohibited";
        return false;
    }
    if (!valid(error)) return false;
    for (const auto& path : {assets_root, artifact_root(), logs_root, temp_root,
                              project_settings_root}) {
        if (!ensure_directory(path, error)) return false;
    }
    return true;
}

std::filesystem::path ProjectContext::artifact_root() const {
    if (runtime_read_only) return packaged_artifact_root;
    return library_root / "Artifacts";
}

std::filesystem::path ProjectContext::artifact_registry_path() const {
    return library_root / "ArtifactRegistry.registry";
}

std::filesystem::path ProjectContext::editor_session_path() const {
    return editor_session_file.empty()
        ? library_root / "EditorSession.json"
        : editor_session_file;
}

} // namespace sentwin::core
