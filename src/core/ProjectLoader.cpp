#include "ProjectLoader.h"
#include "Log.h"

#include <chrono>
#include <fstream>

namespace sentwin::core {
namespace {

bool fail(
    ProjectLoadResult& result,
    ProjectLoadError error,
    std::string message,
    std::filesystem::path related_path = {},
    std::string underlying_error = {}) {
    result.error = error;
    result.message = std::move(message);
    result.related_path = std::move(related_path);
    result.underlying_error = std::move(underlying_error);
    if (Log::core()) {
        SENTWIN_ERROR("Project load failed [{}]: {} path='{}'",
            project_load_error_name(result.error), result.message,
            result.related_path.string());
        SENTWIN_TRACE(
            "ProjectLoad diagnostic: type={} path='{}' detail='{}'",
            project_load_error_name(result.error),
            result.related_path.string(), result.underlying_error);
    }
    return false;
}

std::filesystem::path normalized_absolute(
    const std::filesystem::path& path) {
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    if (error) return {};
    const auto canonical = std::filesystem::weakly_canonical(absolute, error);
    return (error ? absolute : canonical).lexically_normal();
}

bool safe_project_directory(const std::filesystem::path& path) {
    if (path.empty() || path.is_absolute() || path.has_root_path()) return false;
    for (const auto& component : path.lexically_normal())
        if (component == "..") return false;
    return true;
}

bool ensure_directory(
    const std::filesystem::path& path,
    ProjectLoadResult& result) {
    std::error_code error;
    const bool exists = std::filesystem::exists(path, error);
    if (error) {
        return fail(result, ProjectLoadError::RequiredDirectoryFailed,
            "Cannot inspect required Project directory", path,
            error.message());
    }
    if (exists && !std::filesystem::is_directory(path, error)) {
        return fail(result, ProjectLoadError::RequiredDirectoryFailed,
            "Required Project directory path is occupied by a file", path);
    }
    if (!exists) std::filesystem::create_directories(path, error);
    if (error || !std::filesystem::is_directory(path)) {
        return fail(result, ProjectLoadError::RequiredDirectoryFailed,
            "Cannot create required Project directory", path,
            error ? error.message() : std::string("path is not a directory"));
    }
    return true;
}

bool directory_is_readable(
    const std::filesystem::path& path,
    ProjectLoadResult& result) {
    std::error_code error;
    std::filesystem::directory_iterator iterator(path, error);
    if (error) {
        return fail(result, ProjectLoadError::PermissionDenied,
            "Project Assets directory is not readable", path,
            error.message());
    }
    return true;
}

bool directory_is_writable(
    const std::filesystem::path& path,
    ProjectLoadResult& result) {
    std::error_code error;
    const auto permissions = std::filesystem::status(path, error).permissions();
    constexpr auto write_permissions =
        std::filesystem::perms::owner_write |
        std::filesystem::perms::group_write |
        std::filesystem::perms::others_write;
    if (error || (permissions & write_permissions) == std::filesystem::perms::none) {
        return fail(result, ProjectLoadError::PermissionDenied,
            "Project runtime directory is not writable", path,
            error.message());
    }

    const auto probe = path /
        (".sentwin-write-probe-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) +
         ".tmp");
    {
        std::ofstream stream(probe, std::ios::binary | std::ios::trunc);
        if (!stream) {
            return fail(result, ProjectLoadError::PermissionDenied,
                "Project runtime directory is not writable", path,
                "Cannot create write probe");
        }
        stream.put('\0');
        if (!stream) {
            return fail(result, ProjectLoadError::PermissionDenied,
                "Project runtime directory write probe failed", path);
        }
    }
    std::filesystem::remove(probe, error);
    if (error) {
        return fail(result, ProjectLoadError::PermissionDenied,
            "Cannot remove Project directory write probe", path,
            error.message());
    }
    return true;
}

bool prepare_project_directories(
    const ProjectContext& context,
    ProjectLoadResult& result) {
    std::error_code error;
    if (!std::filesystem::is_directory(context.project_root, error)) {
        return fail(result, ProjectLoadError::RequiredDirectoryFailed,
            "ProjectRoot does not exist or is not a directory",
            context.project_root, error.message());
    }
    if (!std::filesystem::is_regular_file(context.project_file, error)) {
        return fail(result, ProjectLoadError::ProjectFileMissing,
            "Project file does not exist or is not a regular file",
            context.project_file, error.message());
    }

    if (!ensure_directory(context.assets_root, result) ||
        !directory_is_readable(context.assets_root, result))
        return false;
    for (const auto& path : {
             context.library_root,
             context.logs_root,
             context.temp_root,
             context.project_settings_root}) {
        if (!ensure_directory(path, result) ||
            !directory_is_writable(path, result))
            return false;
    }
    return true;
}

bool validate_project_directories_read_only(
    const ProjectContext& context,
    ProjectLoadResult& result) {
    std::error_code error;
    if (!std::filesystem::is_directory(context.project_root, error)) {
        return fail(result, ProjectLoadError::RequiredDirectoryFailed,
            "ProjectRoot does not exist or is not a directory",
            context.project_root, error.message());
    }
    if (!std::filesystem::is_regular_file(context.project_file, error)) {
        return fail(result, ProjectLoadError::ProjectFileMissing,
            "Project file does not exist or is not a regular file",
            context.project_file, error.message());
    }
    for (const auto& path : {
             context.assets_root,
             context.library_root,
             context.logs_root,
             context.temp_root,
             context.project_settings_root}) {
        error.clear();
        if (!std::filesystem::is_directory(path, error)) {
            return fail(result, ProjectLoadError::RequiredDirectoryFailed,
                "Required Project directory is missing or is not a directory",
                path, error.message());
        }
    }
    return directory_is_readable(context.assets_root, result);
}

ProjectLoadResult load_project(
    const std::filesystem::path& requested_project_file,
    bool prepare_directories) {
    ProjectLoadResult result;
    const auto project_extension = requested_project_file.extension();
    if (project_extension != ".project" && project_extension != ".nproject") {
        fail(result, ProjectLoadError::ProjectFileInvalid,
            "Project file must use the .project extension",
            requested_project_file);
        return result;
    }
    std::error_code filesystem_error;
    if (!std::filesystem::is_regular_file(
            requested_project_file, filesystem_error)) {
        fail(result, ProjectLoadError::ProjectFileMissing,
            "Project file does not exist", requested_project_file,
            filesystem_error.message());
        return result;
    }

    const auto project_file = normalized_absolute(requested_project_file);
    if (project_file.empty()) {
        fail(result, ProjectLoadError::ProjectFileInvalid,
            "Cannot normalize Project file path", requested_project_file);
        return result;
    }
    const ProjectDescriptorLoadResult descriptor_result =
        ProjectDescriptorSerializer::load_detailed(
            project_file, result.descriptor);
    if (!descriptor_result.success()) {
        ProjectLoadError error = ProjectLoadError::ProjectFileInvalid;
        if (descriptor_result.error ==
            ProjectDescriptorLoadError::UnsupportedFormatVersion)
            error = ProjectLoadError::UnsupportedFormatVersion;
        else if (descriptor_result.error ==
                 ProjectDescriptorLoadError::InvalidProjectUuid)
            error = ProjectLoadError::InvalidProjectUuid;
        else if (descriptor_result.error ==
                 ProjectDescriptorLoadError::EngineVersionMismatch)
            error = ProjectLoadError::EngineVersionMismatch;
        fail(result, error, descriptor_result.message, project_file,
            descriptor_result.detail);
        return result;
    }

    const auto& descriptor = result.descriptor;
    for (const auto& path : {
             descriptor.assets_directory,
             descriptor.library_directory,
             descriptor.logs_directory,
             descriptor.temp_directory,
             descriptor.project_settings_directory}) {
        if (!safe_project_directory(path)) {
            fail(result, ProjectLoadError::UnsafeProjectPath,
                "Project directory escapes ProjectRoot", path);
            return result;
        }
    }

    ProjectContext context;
    context.project_file = project_file;
    context.project_root = project_file.parent_path();
    context.assets_root = normalized_absolute(
        context.project_root / descriptor.assets_directory);
    context.library_root = normalized_absolute(
        context.project_root / descriptor.library_directory);
    context.logs_root = normalized_absolute(
        context.project_root / descriptor.logs_directory);
    context.temp_root = normalized_absolute(
        context.project_root / descriptor.temp_directory);
    context.project_settings_root = normalized_absolute(
        context.project_root / descriptor.project_settings_directory);
    context.project_name = descriptor.project_name;
    context.project_uuid = descriptor.project_uuid;
    std::string context_error;
    if (!context.valid(&context_error)) {
        fail(result, ProjectLoadError::UnsafeProjectPath,
            "ProjectContext contains an unsafe path", project_file,
            context_error);
        return result;
    }
    const bool directories_valid = prepare_directories
        ? prepare_project_directories(context, result)
        : validate_project_directories_read_only(context, result);
    if (!directories_valid) return result;

    result.context = std::move(context);
    result.success = true;
    return result;
}

} // namespace

const char* project_load_error_name(ProjectLoadError error) {
    switch (error) {
    case ProjectLoadError::None: return "None";
    case ProjectLoadError::ProjectFileMissing: return "ProjectFileMissing";
    case ProjectLoadError::ProjectFileInvalid: return "ProjectFileInvalid";
    case ProjectLoadError::UnsupportedFormatVersion: return "UnsupportedFormatVersion";
    case ProjectLoadError::InvalidProjectUuid: return "InvalidProjectUuid";
    case ProjectLoadError::UnsafeProjectPath: return "UnsafeProjectPath";
    case ProjectLoadError::RequiredDirectoryFailed: return "RequiredDirectoryFailed";
    case ProjectLoadError::PermissionDenied: return "PermissionDenied";
    case ProjectLoadError::EngineVersionMismatch: return "EngineVersionMismatch";
    }
    return "Unknown";
}

ProjectLoadResult ProjectLoader::load(
    const std::filesystem::path& requested_project_file) {
    return load_project(requested_project_file, true);
}

ProjectLoadResult ProjectLoader::validate_read_only(
    const std::filesystem::path& requested_project_file) {
    return load_project(requested_project_file, false);
}

} // namespace sentwin::core
