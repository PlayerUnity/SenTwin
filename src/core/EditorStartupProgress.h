#pragma once

#include <filesystem>
#include <fstream>
#include <string>
#include <nlohmann/json.hpp>

namespace sentwin::core::startup {
struct Status {
    std::string token, project, state = "initializing", stage = "Starting Editor", detail;
    uint64_t pid = 0;
};
inline bool read(const std::filesystem::path& path, Status& out) noexcept {
    try {
        std::error_code ec;
        const auto size = std::filesystem::file_size(path, ec);
        if (ec || size > 16384) return false;
        std::ifstream file(path, std::ios::binary);
        const auto j = nlohmann::json::parse(file);
        if (j.at("format_version") != 1) return false;
        Status value{j.at("token"), j.at("project"), j.at("state"),
            j.at("stage"), j.value("detail", ""), j.value("pid", uint64_t{0})};
        if (value.state != "initializing" && value.state != "ready" && value.state != "failed") return false;
        out = std::move(value);
        return true;
    } catch (...) { return false; }
}
bool write(const std::filesystem::path& path, const Status& value) noexcept;
uint64_t process_id() noexcept;
// Process-local reporter. The Hub owns the directory; Editor only replaces its
// pre-created, token-matched status file. No project or installation writes.
inline std::filesystem::path channel;
inline Status current;
inline bool terminal = false;
inline bool configure(const std::filesystem::path& path, const std::string& token) {
    if (path.empty()) return true;
    Status initial;
    if (!path.is_absolute() || !read(path, initial) || initial.token != token ||
        initial.state != "initializing" || initial.pid != 0) return false;
    channel = path; current = std::move(initial); terminal = false;
    current.pid = process_id();
    return true;
}
inline bool pending() { return !channel.empty() && !terminal; }
inline void report(const char* stage, const char* state = "initializing", std::string detail = {}) noexcept {
    if (!pending()) return;
    current.stage = stage; current.state = state; current.detail = std::move(detail);
    write(channel, current);
    terminal = current.state != "initializing";
}
inline bool matches(const Status& value, const std::string& token,
    const std::string& project, uint64_t pid) {
    return value.token == token && value.project == project && value.pid == pid;
}
struct ExitGuard {
    ~ExitGuard() { report("Startup failed", "failed", "Editor exited before initialization completed; see Editor log."); }
};
} // namespace sentwin::core::startup
