#include "../../src/core/EditorUserDataContext.h"
#include "../../src/core/EditorRuntimeContext.h"
#include "../../src/core/ProjectContext.h"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
}

int main() {
    const auto root = std::filesystem::temp_directory_path() /
        std::filesystem::path(u8"SenTwin用户数据测试");
    std::filesystem::remove_all(root);
    const auto local_app_data = root /
        std::filesystem::path(u8"中文用户/AppData/Local");
    std::filesystem::create_directories(local_app_data);

    const auto windows =
        sentwin::core::EditorUserDataContext::from_windows_local_app_data(
            local_app_data);
    const auto expected_root = std::filesystem::absolute(
        local_app_data / "SenTwin/Editor").lexically_normal();
    require(windows.user_settings_root == expected_root,
            "Windows UserSettingsRoot is invalid");
    require(windows.settings_file == expected_root / "EditorSettings.json" &&
                windows.editor_logs_root == expected_root / "Logs" &&
                windows.sessions_root == expected_root / "Sessions",
            "Editor user data child paths are invalid");
    std::string error;
    require(windows.valid(nullptr, nullptr, &error), error.c_str());
    require(windows.ensure_writable_directories(&error), error.c_str());
    require(std::filesystem::is_directory(windows.editor_logs_root),
            "Writable Editor Logs directory was not created");

    const auto xdg =
        sentwin::core::EditorUserDataContext::from_xdg_config_home(
            root / "xdg");
    require(xdg.user_settings_root == std::filesystem::absolute(
                root / "xdg/SenTwin/Editor").lexically_normal(),
            "XDG UserSettingsRoot is invalid");

    sentwin::core::EditorRuntimeContext editor;
    editor.installation_root = root / "EditorInstall";
    auto invalid_install = windows;
    invalid_install.user_settings_root = editor.installation_root / "UserData";
    invalid_install.settings_file = invalid_install.user_settings_root / "EditorSettings.json";
    invalid_install.editor_logs_root = invalid_install.user_settings_root / "Logs";
    invalid_install.sessions_root = invalid_install.user_settings_root / "Sessions";
    require(!invalid_install.valid(&editor, nullptr),
            "InstallationRoot was accepted as Editor user data");

    const auto project = sentwin::core::ProjectContext::legacy_development(
        root / "Project", "Project",
        "11111111-2222-4333-8444-555555555555");
    auto invalid_project = windows;
    invalid_project.user_settings_root = project.project_root / "UserData";
    invalid_project.settings_file = invalid_project.user_settings_root / "EditorSettings.json";
    invalid_project.editor_logs_root = invalid_project.user_settings_root / "Logs";
    invalid_project.sessions_root = invalid_project.user_settings_root / "Sessions";
    require(!invalid_project.valid(nullptr, &project),
            "ProjectRoot was accepted as Editor user data");

    const auto blocked_root = root / "Blocked/SenTwin/Editor";
    std::filesystem::create_directories(blocked_root);
    std::ofstream(blocked_root / "Logs") << "not a directory";
    const auto blocked =
        sentwin::core::EditorUserDataContext::from_windows_local_app_data(
            root / "Blocked");
    require(!blocked.ensure_writable_directories(),
            "Non-writable Editor user directory setup was accepted");

    std::filesystem::remove_all(root);
    std::cout << "EditorUserDataContext tests passed\n";
    return 0;
}
