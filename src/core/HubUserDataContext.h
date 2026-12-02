#pragma once

#include <filesystem>
#include <string>

namespace sentwin::core {

struct HubUserDataContext {
    std::filesystem::path root;
    std::filesystem::path settings_file;
    std::filesystem::path installed_editors_file;
    std::filesystem::path recent_projects_file;
    std::filesystem::path logs_root;

    static HubUserDataContext discover();
    static HubUserDataContext from_windows_local_app_data(
        const std::filesystem::path& local_app_data);
    static HubUserDataContext from_xdg_config_home(
        const std::filesystem::path& xdg_config_home);
    bool valid(std::string* error = nullptr) const;
    bool ensure_writable_directories(std::string* error = nullptr) const;
    bool migrate_recognized_legacy_files(
        const std::filesystem::path& legacy_editor_root,
        std::string* error = nullptr) const;
};

} // namespace sentwin::core
