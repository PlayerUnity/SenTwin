#include "../../src/hub/EditorLaunchService.h"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
}

int main() {
    using namespace nexus::hub;
    namespace core = nexus::core;
    const auto root = (std::filesystem::temp_directory_path() /
        L"Nexus Editor Launch 中文 Tests").lexically_normal();
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / L"Project With 空格");
    const auto executable = (root / L"Editor 安装/NexusEditor.exe").lexically_normal();
    std::filesystem::create_directories(executable.parent_path());
    std::ofstream(executable).put('\0');

    core::ProjectContext project;
    project.project_root = (root / L"Project With 空格").lexically_normal();
    project.project_file = project.project_root / L"数字孪生.nproject";
    project.assets_root = project.project_root / "Assets";
    project.library_root = project.project_root / "Library";
    project.logs_root = project.project_root / "Logs";
    project.temp_root = project.project_root / "Temp";
    project.project_settings_root = project.project_root / "ProjectSettings";
    project.project_name = "数字孪生";
    project.project_uuid = "e56b77cd-9b41-4ef6-9d2b-995689e31a5b";

    HubRuntimeContext runtime;
    runtime.nexus_editor_executable = executable;
    const auto original_working_directory = std::filesystem::current_path();
    std::filesystem::path received_executable;
    std::vector<std::string> received_arguments;
    uint64_t next_process_id = 100;
    bool process_running = true;
    uint64_t focused_process = 0;
    EditorLaunchService service([&](const std::filesystem::path& value,
            const std::vector<std::string>& arguments) {
        received_executable = value;
        received_arguments = arguments;
        EditorLaunchResult launched;
        launched.success = true;
        launched.editor_executable = value;
        launched.arguments = arguments;
        launched.process_id = next_process_id++;
        return launched;
    }, [&](uint64_t) { return process_running; },
       [&](uint64_t process_id, std::string*) {
           focused_process = process_id;
           return true;
       });
    const auto result = service.launch(project, runtime, "0.1.0");
    require(result.success, "Valid ProjectContext did not launch");
    require(received_executable == executable,
        "HubRuntimeContext Editor executable was not used");
    require(received_arguments.size() == 2 &&
            received_arguments[0] == "--project" &&
            std::filesystem::u8path(received_arguments[1]) ==
                project.project_file,
        "Absolute Unicode Project argument was not preserved");
    require(std::filesystem::current_path() == original_working_directory,
        "Editor launch changed the Hub Current Working Directory");
    require(service.processes().size() == 1 &&
            service.processes()[0].project_uuid == project.project_uuid &&
            service.processes()[0].process_id == 100 &&
            service.processes()[0].start_time > 0 &&
            service.processes()[0].state == EditorProcessState::Running,
        "Successful launch was not tracked");
    const auto duplicate = service.launch(project, runtime, "0.1.0");
    require(!duplicate.success && duplicate.error ==
            EditorLaunchError::AlreadyRunning &&
            duplicate.existing_process &&
            duplicate.existing_process->process_id == 100,
        "Duplicate Project launch was not intercepted");
    std::string focus_error;
    require(service.focus_existing(project.project_uuid, &focus_error) &&
            focused_process == 100,
        "Existing Project process was not focused");
    const auto forced = service.launch(project, runtime, "0.1.0", true);
    require(forced.success && forced.process_id == 101 &&
            service.processes().size() == 2,
        "Explicit new Editor instance was not launched");
    process_running = false;
    service.refresh_process_states();
    require(service.processes()[0].state == EditorProcessState::Exited &&
            service.processes()[1].state == EditorProcessState::Exited,
        "Exited Editor processes were not detected");

    auto invalid_project = project;
    invalid_project.project_file = "relative.nproject";
    require(service.launch(invalid_project, runtime, "0.1.0").error ==
            EditorLaunchError::InvalidProjectContext,
        "Relative Project path was not rejected");
    std::filesystem::remove(executable);
    require(service.launch(project, runtime, "0.1.0").error ==
            EditorLaunchError::InvalidEditorExecutable,
        "Missing Editor executable was not rejected");

    std::ofstream(executable).put('\0');
    EditorLaunchService failing_service(
        [](const std::filesystem::path& value,
           const std::vector<std::string>& arguments) {
            EditorLaunchResult failure;
            failure.error = EditorLaunchError::LaunchFailed;
            failure.editor_executable = value;
            failure.arguments = arguments;
            failure.message = "simulated failure";
            failure.system_error = "5";
            return failure;
        });
    require(failing_service.launch(project, runtime, "0.1.0").error ==
            EditorLaunchError::LaunchFailed &&
            failing_service.processes().empty(),
        "Failed launch was incorrectly tracked");

    process_running = true;
    {
        EditorLaunchService closing_hub_service(
            [&](const std::filesystem::path& value,
                const std::vector<std::string>& arguments) {
                EditorLaunchResult launched;
                launched.success = true;
                launched.editor_executable = value;
                launched.arguments = arguments;
                launched.process_id = 500;
                return launched;
            }, [&](uint64_t) { return process_running; });
        require(closing_hub_service.launch(project, runtime, "0.1.0").success,
            "Hub-close process test did not launch");
    }
    require(process_running,
        "Destroying EditorLaunchService terminated the Editor process");

    size_t compatibility_launch_count = 0;
    EditorLaunchService compatibility_service(
        [&](const std::filesystem::path& value,
            const std::vector<std::string>& arguments) {
            ++compatibility_launch_count;
            EditorLaunchResult launched;
            launched.success = true;
            launched.editor_executable = value;
            launched.arguments = arguments;
            launched.process_id = 700 + compatibility_launch_count;
            return launched;
        }, [](uint64_t) { return false; });
    const auto warning = compatibility_service.launch(
        project, runtime, "0.1.1");
    require(!warning.success && warning.error ==
            EditorLaunchError::VersionWarning &&
            compatibility_launch_count == 0,
        "Patch version difference did not require confirmation");
    require(compatibility_service.launch(
            project, runtime, "0.1.1", false, true).success &&
            compatibility_launch_count == 1,
        "Confirmed patch version warning did not launch");
    const auto incompatible = compatibility_service.launch(
        project, runtime, "0.2.0");
    require(!incompatible.success && incompatible.error ==
            EditorLaunchError::VersionIncompatible &&
            compatibility_launch_count == 1,
        "Incompatible minor version was not blocked");
    require(compatibility_service.launch(project, runtime, "invalid").error ==
            EditorLaunchError::VersionIncompatible,
        "Invalid Engine version was not blocked");

    std::filesystem::remove_all(root);
    std::cout << "EditorLaunchService tests passed\n";
    return 0;
}
