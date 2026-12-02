#include "EditorLaunchService.h"

#include "../core/Utf8Path.h"
#include "../platform/LinuxDesktop.h"

#include <algorithm>
#include <chrono>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <spawn.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <cerrno>
extern char** environ;
#endif

namespace sentwin::hub {
namespace {

EditorLaunchResult fail(EditorLaunchError error,
    const std::filesystem::path& executable,
    std::vector<std::string> arguments,
    std::string message,
    std::string system_error = {}) {
    EditorLaunchResult result;
    result.error = error;
    result.editor_executable = executable;
    result.arguments = std::move(arguments);
    result.message = std::move(message);
    result.system_error = std::move(system_error);
    return result;
}

#ifdef _WIN32
std::wstring quote_windows_argument(const std::wstring& value) {
    std::wstring result = L"\"";
    size_t slashes = 0;
    for (const wchar_t character : value) {
        if (character == L'\\') {
            ++slashes;
            continue;
        }
        if (character == L'\"') {
            result.append(slashes * 2 + 1, L'\\');
            result.push_back(L'\"');
        } else {
            result.append(slashes, L'\\');
            result.push_back(character);
        }
        slashes = 0;
    }
    result.append(slashes * 2, L'\\');
    result.push_back(L'\"');
    return result;
}
#endif

EditorLaunchResult default_launch(const std::filesystem::path& executable,
    const std::vector<std::string>& arguments) {
#ifdef _WIN32
    std::wstring command_line = quote_windows_argument(executable.wstring());
    for (const auto& argument : arguments) {
        command_line.push_back(L' ');
        command_line += quote_windows_argument(
            std::filesystem::u8path(argument).wstring());
    }
    std::vector<wchar_t> mutable_command(
        command_line.begin(), command_line.end());
    mutable_command.push_back(L'\0');
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (CreateProcessW(executable.c_str(), mutable_command.data(), nullptr,
            nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process) == FALSE) {
        return fail(EditorLaunchError::LaunchFailed, executable, arguments,
            "Windows could not start Editor",
            std::to_string(GetLastError()));
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    EditorLaunchResult result;
    result.success = true;
    result.editor_executable = executable;
    result.arguments = arguments;
    result.process_id = process.dwProcessId;
    return result;
#else
    std::vector<std::string> storage;
    storage.push_back(executable.string());
    storage.insert(storage.end(), arguments.begin(), arguments.end());
    std::vector<char*> argv;
    for (auto& value : storage) argv.push_back(value.data());
    argv.push_back(nullptr);
    pid_t process = 0;
    const int code = posix_spawn(
        &process, executable.c_str(), nullptr, nullptr, argv.data(), environ);
    if (code != 0)
        return fail(EditorLaunchError::LaunchFailed, executable, arguments,
            "The operating system could not start Editor",
            std::to_string(code));
    EditorLaunchResult result;
    result.success = true;
    result.editor_executable = executable;
    result.arguments = arguments;
    result.process_id = static_cast<uint64_t>(process);
    return result;
#endif
}

bool default_process_running(uint64_t process_id) {
#ifdef _WIN32
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
        static_cast<DWORD>(process_id));
    if (process == nullptr) return false;
    DWORD exit_code = 0;
    const bool running = GetExitCodeProcess(process, &exit_code) != FALSE &&
        exit_code == STILL_ACTIVE;
    CloseHandle(process);
    return running;
#else
    if (process_id == 0) return false;
    int status = 0;
    const auto waited = waitpid(static_cast<pid_t>(process_id), &status, WNOHANG);
    if (waited == static_cast<pid_t>(process_id)) return false;
    if (waited == 0) return true;
    return kill(static_cast<pid_t>(process_id), 0) == 0 || errno == EPERM;
#endif
}

bool default_focus(uint64_t process_id, std::string* error) {
#ifdef _WIN32
    struct Search { DWORD process_id; HWND window = nullptr; } search{
        static_cast<DWORD>(process_id)};
    EnumWindows([](HWND window, LPARAM parameter) -> BOOL {
        auto& value = *reinterpret_cast<Search*>(parameter);
        DWORD owner = 0;
        GetWindowThreadProcessId(window, &owner);
        if (owner == value.process_id && IsWindowVisible(window) &&
            GetWindow(window, GW_OWNER) == nullptr) {
            value.window = window;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    if (search.window == nullptr) {
        if (error) *error = "No visible Editor window was found";
        return false;
    }
    if (IsIconic(search.window)) ShowWindow(search.window, SW_RESTORE);
    if (SetForegroundWindow(search.window) != FALSE) return true;
    if (error) *error = "Windows did not allow Editor to receive focus";
    return false;
#elif defined(__linux__)
    if (!std::getenv("DISPLAY")) {
        if (error) *error = "Activating Editor requires an X11 desktop session";
        return false;
    }
    std::string windows;
    if (sentwin::platform::linux_desktop::run({"xdotool", "search", "--onlyvisible", "--pid", std::to_string(process_id)},
            &windows, error) != 0 || windows.empty()) {
        if (error) *error = "No visible Editor window found; install xdotool for X11 window activation";
        return false;
    }
    const auto window = windows.substr(0, windows.find('\n'));
    return sentwin::platform::linux_desktop::run({"xdotool", "windowactivate", "--sync", window}, nullptr, error) == 0;
#else
    if (error) *error = "Focusing Editor is not implemented on this platform";
    return false;
#endif
}

} // namespace

EditorLaunchService::EditorLaunchService(NativeLauncher launcher,
    ProcessRunningQuery running_query, ProcessFocusOperation focus)
    : launcher_(launcher ? std::move(launcher) : default_launch),
      running_query_(running_query ? std::move(running_query) : default_process_running),
      focus_(focus ? std::move(focus) : default_focus) {}

EditorLaunchResult EditorLaunchService::launch(
    const core::ProjectContext& project,
    const EditorInstallation& editor_installation,
    bool allow_new_instance,
    const std::filesystem::path& startup_status,
    const std::string& startup_token) {
    std::vector<std::string> arguments{
        "--project", core::path_to_utf8(project.project_file)};
    if (!startup_status.empty()) {
        arguments.insert(arguments.end(), {"--startup-status", core::path_to_utf8(startup_status),
            "--startup-token", startup_token});
    }
    std::string context_error;
    if (!project.valid(&context_error) ||
        !project.project_file.is_absolute() ||
        !std::filesystem::is_regular_file(project.project_file)) {
        return fail(EditorLaunchError::InvalidProjectContext,
            editor_installation.editor_executable, arguments,
            "ProjectContext is invalid", context_error);
    }
    const auto executable = editor_installation.editor_executable;
    std::error_code filesystem_error;
    const auto relative = executable.lexically_normal().lexically_relative(
        editor_installation.installation_root.lexically_normal());
    if (editor_installation.editor_id.empty() ||
        editor_installation.editor_version.empty() ||
        !editor_installation.installation_root.is_absolute() ||
        !executable.is_absolute() || relative.empty() ||
        *relative.begin() == ".." ||
        !std::filesystem::is_regular_file(executable, filesystem_error)) {
        return fail(EditorLaunchError::InvalidEditorExecutable,
            executable, arguments,
            "Editor executable is missing or invalid",
            filesystem_error.message());
    }
    refresh_process_states();
    if (!allow_new_instance) {
        const auto existing = std::find_if(processes_.begin(), processes_.end(),
            [&](const EditorProcessRecord& record) {
                return record.project_uuid == project.project_uuid &&
                    record.state == EditorProcessState::Running;
            });
        if (existing != processes_.end()) {
            auto result = fail(EditorLaunchError::AlreadyRunning,
                executable, arguments,
                "This Project is already open in Editor");
            result.existing_process = *existing;
            return result;
        }
    }
    auto result = launcher_(executable, arguments);
    if (result.success && result.process_id != 0) {
        const auto now = std::chrono::system_clock::now().time_since_epoch();
        processes_.push_back({editor_installation.editor_id.value,
            editor_installation.editor_version, project.project_uuid,
            result.process_id,
            std::chrono::duration_cast<std::chrono::milliseconds>(now).count(),
            executable, EditorProcessState::Running});
    }
    return result;
}

void EditorLaunchService::refresh_process_states() {
    for (auto& process : processes_)
        if (process.state == EditorProcessState::Running &&
            !running_query_(process.process_id))
            process.state = EditorProcessState::Exited;
}

bool EditorLaunchService::focus_existing(
    std::string_view project_uuid, std::string* error) {
    refresh_process_states();
    const auto process = std::find_if(processes_.rbegin(), processes_.rend(),
        [&](const EditorProcessRecord& record) {
            return record.project_uuid == project_uuid &&
                record.state == EditorProcessState::Running;
        });
    if (process == processes_.rend()) {
        if (error) *error = "No running Editor process was found for this Project";
        return false;
    }
    return focus_(process->process_id, error);
}

const char* editor_launch_error_name(EditorLaunchError error) {
    switch (error) {
    case EditorLaunchError::None: return "None";
    case EditorLaunchError::InvalidProjectContext: return "InvalidProjectContext";
    case EditorLaunchError::InvalidEditorExecutable: return "InvalidEditorExecutable";
    case EditorLaunchError::LaunchFailed: return "LaunchFailed";
    case EditorLaunchError::AlreadyRunning: return "AlreadyRunning";
    case EditorLaunchError::VersionWarning: return "VersionWarning";
    case EditorLaunchError::VersionIncompatible: return "VersionIncompatible";
    }
    return "Unknown";
}

} // namespace sentwin::hub
