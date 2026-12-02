#include "HubUserDataContext.h"

#include <chrono>
#include <cstdlib>
#include <fstream>

namespace sentwin::core {
namespace {
std::filesystem::path absolute_normal(const std::filesystem::path& path) {
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    return (error ? path : absolute).lexically_normal();
}
bool within(const std::filesystem::path& root, const std::filesystem::path& path) {
    const auto relative = path.lexically_normal().lexically_relative(root.lexically_normal());
    return !relative.empty() && *relative.begin() != "..";
}
bool writable(const std::filesystem::path& path, std::string* error) {
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    if (ec || !std::filesystem::is_directory(path)) {
        if (error) *error = "Cannot create Hub user directory: " + path.string();
        return false;
    }
    const auto probe = path / ".sentwin-hub-write-probe.tmp";
    std::ofstream stream(probe, std::ios::binary | std::ios::trunc);
    if (!stream) { if (error) *error = "Hub user directory is not writable"; return false; }
    stream.close(); std::filesystem::remove(probe, ec); return !ec;
}
HubUserDataContext make(const std::filesystem::path& config) {
    HubUserDataContext value;
    value.root = absolute_normal(config / "SenTwin/Hub");
    value.settings_file = value.root / "HubSettings.json";
    value.installed_editors_file = value.root / "InstalledEditors.json";
    value.recent_projects_file = value.root / "RecentProjects.json";
    value.logs_root = value.root / "Logs";
    return value;
}
}
HubUserDataContext HubUserDataContext::discover() {
#ifdef _WIN32
    if (const wchar_t* path = _wgetenv(L"LOCALAPPDATA")) return from_windows_local_app_data(path);
#else
    if (const char* path = std::getenv("XDG_CONFIG_HOME"); path && *path && std::filesystem::path(path).is_absolute())
        return from_xdg_config_home(path);
    if (const char* path = std::getenv("HOME"); path && *path && std::filesystem::path(path).is_absolute())
        return from_xdg_config_home(std::filesystem::path(path) / ".config");
#endif
    return {};
}
HubUserDataContext HubUserDataContext::from_windows_local_app_data(const std::filesystem::path& path) { return make(path); }
HubUserDataContext HubUserDataContext::from_xdg_config_home(const std::filesystem::path& path) { return make(path); }
bool HubUserDataContext::valid(std::string* error) const {
    if (root.empty() || !within(root, settings_file) || !within(root, installed_editors_file) ||
        !within(root, recent_projects_file) || !within(root, logs_root)) {
        if (error) *error = "Hub user data paths are incomplete or unsafe"; return false;
    }
    return true;
}
bool HubUserDataContext::ensure_writable_directories(std::string* error) const {
    return valid(error) && writable(root, error) && writable(logs_root, error);
}
bool HubUserDataContext::migrate_recognized_legacy_files(
    const std::filesystem::path& legacy, std::string* error) const {
    if (!ensure_writable_directories(error)) return false;
    for (const auto& pair : {std::pair{"HubSettings.json", settings_file},
             std::pair{"InstalledEditors.json", installed_editors_file},
             std::pair{"RecentProjects.json", recent_projects_file}}) {
        const auto source = legacy / pair.first;
        std::error_code ec;
        if (std::filesystem::is_regular_file(source, ec) &&
            !std::filesystem::exists(pair.second, ec)) {
            std::filesystem::copy_file(source, pair.second,
                std::filesystem::copy_options::none, ec);
            if (ec) { if (error) *error = ec.message(); return false; }
        }
    }
    return true;
}
} // namespace sentwin::core
