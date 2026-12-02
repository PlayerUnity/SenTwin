#pragma once

#ifdef __linux__
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <spawn.h>
#include <string>
#include <thread>
#include <vector>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace sentwin::platform::linux_desktop {

// Arguments are passed directly to exec, never interpreted by a shell.
inline int run(std::vector<std::string> arguments, std::string* output = nullptr,
    std::string* error = nullptr, const std::string* input = nullptr,
    bool detached = false) {
    if (arguments.empty()) return EINVAL;
    int capture[2] = {-1, -1};
    if (output && pipe2(capture, O_CLOEXEC) != 0) return errno;
    FILE* input_file = input ? std::tmpfile() : nullptr;
    if (input && (!input_file ||
        std::fwrite(input->data(), 1, input->size(), input_file) != input->size())) {
        if (input_file) std::fclose(input_file);
        if (output) { close(capture[0]); close(capture[1]); }
        return EIO;
    }
    if (input_file) std::rewind(input_file);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    if (input_file) posix_spawn_file_actions_adddup2(&actions, fileno(input_file), STDIN_FILENO);
    if (output) {
        posix_spawn_file_actions_adddup2(&actions, capture[1], STDOUT_FILENO);
        posix_spawn_file_actions_addclose(&actions, capture[0]);
        posix_spawn_file_actions_addclose(&actions, capture[1]);
    }
    std::vector<char*> argv;
    for (auto& argument : arguments) argv.push_back(argument.data());
    argv.push_back(nullptr);
    pid_t child = 0;
    const int code = posix_spawnp(&child, argv[0], &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (input_file) std::fclose(input_file);
    if (output) close(capture[1]);
    if (code != 0) {
        if (output) close(capture[0]);
        if (error) *error = std::strerror(code);
        return code;
    }
    if (detached && !output) {
        std::thread([child] { int status; while (waitpid(child, &status, 0) < 0 && errno == EINTR) {} }).detach();
        return 0;
    }
    if (output) {
        output->clear();
        char buffer[4096];
        ssize_t count;
        while ((count = read(capture[0], buffer, sizeof(buffer))) != 0) {
            if (count < 0) { if (errno == EINTR) continue; break; }
            if (output->size() < 1024 * 1024) output->append(buffer, static_cast<size_t>(count));
        }
        close(capture[0]);
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0) {
        if (errno == EINTR) continue;
        if (error) *error = std::strerror(errno);
        return errno;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

inline bool open(const std::filesystem::path& path, std::string* error = nullptr) {
    return run({"xdg-open", path.string()}, nullptr, error, nullptr, true) == 0;
}

inline bool copy(const std::string& text, std::string* error = nullptr) {
    if (std::getenv("WAYLAND_DISPLAY") &&
        run({"wl-copy"}, nullptr, error, &text) == 0) return true;
    if (run({"xclip", "-selection", "clipboard"}, nullptr, error, &text) == 0) return true;
    if (error) *error = "Install xclip (X11) or wl-clipboard (Wayland) to copy paths";
    return false;
}

inline std::optional<std::filesystem::path> choose_file(const std::string& title,
    bool directory = false, bool save = false,
    const std::filesystem::path& initial = {}, const std::string& filter = {},
    std::string* error = nullptr) {
    if (error) error->clear();
    std::vector<std::string> qt_arguments{"kdialog", "--title", title,
        directory ? "--getexistingdirectory" : save ? "--getsavefilename" : "--getopenfilename"};
    qt_arguments.push_back(initial.empty() ? (std::getenv("HOME") ? std::getenv("HOME") : "/") : initial.string());
    if (!directory && !filter.empty()) {
        const auto separator = filter.find('|');
        qt_arguments.push_back(separator == std::string::npos ? filter : filter.substr(separator + 1));
    }
    std::string selection;
    // Kylin's Qt desktop supports KDialog. Some Kylin GTK/Zenity builds crash
    // inside their file chooser; prefer Qt and retain Zenity for other desktops.
    int code = run(std::move(qt_arguments), &selection);
    std::vector<std::string> arguments{"zenity", "--file-selection", "--title=" + title};
    if (directory) arguments.emplace_back("--directory");
    if (save) { arguments.emplace_back("--save"); arguments.emplace_back("--confirm-overwrite"); }
    if (!initial.empty()) arguments.push_back("--filename=" + initial.string());
    if (!filter.empty()) arguments.push_back("--file-filter=" + filter);
    if (code != 0 && code != 1) code = run(std::move(arguments), &selection, error);
    if (code == 1) return std::nullopt; // User cancelled.
    if (code != 0) {
        if (error) *error = "File selection failed; install kdialog or zenity and run inside the desktop session";
        return std::nullopt;
    }
    if (!selection.empty() && selection.back() == '\n') selection.pop_back();
    const auto path = std::filesystem::u8path(selection);
    if (path.empty() || !path.is_absolute()) return std::nullopt;
    return path.lexically_normal();
}

} // namespace sentwin::platform::linux_desktop
#endif
