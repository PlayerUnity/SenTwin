#include "EditorUserDataContext.h"

#include "EditorRuntimeContext.h"
#include "ProjectContext.h"

#include <chrono>
#include <cstdlib>
#include <fstream>

namespace sentwin::core {
namespace {

std::filesystem::path normalized_absolute(const std::filesystem::path& path) {
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    return (error ? path : absolute).lexically_normal();
}

bool path_within(
    const std::filesystem::path& root,
    const std::filesystem::path& candidate) {
    if (root.empty() || candidate.empty()) return false;
    const auto relative = candidate.lexically_normal().lexically_relative(
        root.lexically_normal());
    return !relative.empty() && *relative.begin() != "..";
}

bool ensure_writable_directory(
    const std::filesystem::path& path,
    std::string* error) {
    std::error_code filesystem_error;
    std::filesystem::create_directories(path, filesystem_error);
    if (filesystem_error || !std::filesystem::is_directory(path)) {
        if (error) *error = "Cannot create Editor user directory '" +
            path.string() + "': " + filesystem_error.message();
        return false;
    }
    const auto probe = path /
        (".sentwin-editor-write-probe-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) +
         ".tmp");
    {
        std::ofstream stream(probe, std::ios::binary | std::ios::trunc);
        if (!stream) {
            if (error) *error = "Editor user directory is not writable: " +
                path.string();
            return false;
        }
        stream.put('\0');
    }
    std::filesystem::remove(probe, filesystem_error);
    if (filesystem_error) {
        if (error) *error = "Cannot remove Editor user write probe: " +
            filesystem_error.message();
        return false;
    }
    return true;
}

EditorUserDataContext from_config_root(
    const std::filesystem::path& configuration_root) {
    EditorUserDataContext result;
    result.user_settings_root = normalized_absolute(
        configuration_root / "SenTwin" / "Editor");
    result.settings_file = result.user_settings_root / "EditorSettings.json";
    result.editor_logs_root = result.user_settings_root / "Logs";
    result.sessions_root = result.user_settings_root / "Sessions";
    return result;
}

} // namespace

EditorUserDataContext EditorUserDataContext::discover() {
#ifdef _WIN32
    if (const wchar_t* local_app_data = _wgetenv(L"LOCALAPPDATA"))
        return from_windows_local_app_data(local_app_data);
#else
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg && std::filesystem::path(xdg).is_absolute())
        return from_xdg_config_home(std::filesystem::u8path(xdg));
    if (const char* user_home = std::getenv("HOME"); user_home && *user_home && std::filesystem::path(user_home).is_absolute())
        return from_xdg_config_home(
            std::filesystem::u8path(user_home) / ".config");
#endif
    return {};
}

EditorUserDataContext EditorUserDataContext::from_windows_local_app_data(
    const std::filesystem::path& local_app_data) {
    return from_config_root(local_app_data);
}

EditorUserDataContext EditorUserDataContext::from_xdg_config_home(
    const std::filesystem::path& xdg_config_home) {
    return from_config_root(xdg_config_home);
}

std::filesystem::path EditorUserDataContext::last_project_file() const {
    return user_settings_root / "LastProject.txt";
}
std::filesystem::path EditorUserDataContext::project_session_file(
    std::string_view project_uuid) const {
    return sessions_root / std::filesystem::u8path(project_uuid) /
        "EditorSession.json";
}

bool EditorUserDataContext::valid(
    const EditorRuntimeContext* editor_context,
    const ProjectContext* project_context,
    std::string* error) const {
    if (user_settings_root.empty() || settings_file.empty() ||
        editor_logs_root.empty() ||
        sessions_root.empty()) {
        if (error) *error = "Editor user data paths are incomplete";
        return false;
    }
    if (!path_within(user_settings_root, settings_file) ||
        !path_within(user_settings_root, editor_logs_root) ||
        !path_within(user_settings_root, sessions_root)) {
        if (error) *error = "Editor user data path escapes UserSettingsRoot";
        return false;
    }
    if (editor_context &&
        (path_within(editor_context->installation_root, user_settings_root) ||
         path_within(user_settings_root, editor_context->installation_root))) {
        if (error) *error = "Editor user data must not use InstallationRoot";
        return false;
    }
    if (project_context &&
        (path_within(project_context->project_root, user_settings_root) ||
         path_within(user_settings_root, project_context->project_root))) {
        if (error) *error = "Editor user data must not use ProjectRoot";
        return false;
    }
    return true;
}

bool EditorUserDataContext::ensure_writable_directories(
    std::string* error) const {
    if (!valid(nullptr, nullptr, error)) return false;
    return ensure_writable_directory(user_settings_root, error) &&
        ensure_writable_directory(editor_logs_root, error) &&
        ensure_writable_directory(sessions_root, error);
}

} // namespace sentwin::core
