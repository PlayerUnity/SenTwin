#include "../../src/hub/HubPlatformShell.h"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
}

int main() {
    using namespace sentwin::hub;
    const auto root = (std::filesystem::temp_directory_path() /
        L"SenTwin Hub Shell 中文 Tests").lexically_normal();
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    const auto project_file = (root / L"数字 孪生.project").lexically_normal();
    std::ofstream(project_file).put('\0');

    std::filesystem::path revealed;
    std::filesystem::path copied;
    HubPlatformShell shell(
        [&](const std::filesystem::path& path) {
            revealed = path;
            return HubShellResult{HubShellError::None, {}, path, {}, true};
        },
        [&](const std::filesystem::path& path) {
            copied = path;
            return HubShellResult{HubShellError::None, {}, path, {}, true};
        });
    require(shell.reveal_project_file(project_file).success &&
            revealed == project_file,
        "Unicode Project path was not passed safely to reveal operation");
    require(shell.copy_project_path(project_file).success &&
            copied == project_file,
        "Normalized Project path was not passed safely to copy operation");

    const auto relative = std::filesystem::path("Project.project");
    require(shell.reveal_project_file(relative).error ==
            HubShellError::PathNotAbsolute,
        "Relative path was not rejected");
    require(shell.copy_project_path(root / "Missing.project").error ==
            HubShellError::PathMissing,
        "Missing Project path was not rejected");
    require(shell.copy_project_path(root / "NotProject.txt").error ==
            HubShellError::NotProjectFile,
        "Non-project file was not rejected");
    require(revealed == project_file && copied == project_file,
        "Invalid path reached a platform operation");

    std::filesystem::remove_all(root);
    std::cout << "HubPlatformShell tests passed\n";
    return 0;
}
