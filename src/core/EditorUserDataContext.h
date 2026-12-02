#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace sentwin::core {

struct EditorRuntimeContext;
struct ProjectContext;

struct EditorUserDataContext {
    std::filesystem::path user_settings_root;
    std::filesystem::path settings_file;
    std::filesystem::path editor_logs_root;
    std::filesystem::path sessions_root;

    static EditorUserDataContext discover();
    static EditorUserDataContext from_windows_local_app_data(
        const std::filesystem::path& local_app_data);
    static EditorUserDataContext from_xdg_config_home(
        const std::filesystem::path& xdg_config_home);

    std::filesystem::path last_project_file() const;
    std::filesystem::path project_session_file(std::string_view project_uuid) const;
    bool valid(
        const EditorRuntimeContext* editor_context = nullptr,
        const ProjectContext* project_context = nullptr,
        std::string* error = nullptr) const;
    bool ensure_writable_directories(std::string* error = nullptr) const;
};

} // namespace sentwin::core
