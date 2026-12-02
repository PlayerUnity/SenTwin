#include "EditorStartupProgress.h"
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace sentwin::core::startup {
uint64_t process_id() noexcept {
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return static_cast<uint64_t>(getpid());
#endif
}
bool write(const std::filesystem::path& path, const Status& value) noexcept {
    try {
        auto temporary = path; temporary += ".tmp";
        {
            std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            file << nlohmann::json{{"format_version", 1}, {"token", value.token},
                {"project", value.project}, {"pid", value.pid}, {"state", value.state},
                {"stage", value.stage}, {"detail", value.detail}}.dump();
            file.flush();
            if (!file) return false;
        }
#ifdef _WIN32
        return MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
#else
        std::filesystem::rename(temporary, path);
        return true;
#endif
    } catch (...) { return false; }
}
}
