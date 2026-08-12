#pragma once

#include <filesystem>
#include <string>

namespace nexus::core {

struct EditorRuntimeContext;
struct ProjectContext;

struct EditorUserDataContext {
    std::filesystem::path user_settings_root;
    std::filesystem::path recent_projects_file;
    std::filesystem::path editor_logs_root;

    static EditorUserDataContext discover();
    static EditorUserDataContext from_windows_local_app_data(
        const std::filesystem::path& local_app_data);
    static EditorUserDataContext from_xdg_config_home(
        const std::filesystem::path& xdg_config_home);

    std::filesystem::path last_project_file() const;
    bool valid(
        const EditorRuntimeContext* editor_context = nullptr,
        const ProjectContext* project_context = nullptr,
        std::string* error = nullptr) const;
    bool ensure_writable_directories(std::string* error = nullptr) const;
};

} // namespace nexus::core
