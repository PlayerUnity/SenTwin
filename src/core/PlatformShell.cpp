#include "PlatformShell.h"
#include "../platform/LinuxDesktop.h"

#include <utility>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#endif

namespace sentwin::core {
namespace {

PlatformShellResult failure(PlatformShellError error, std::string message,
    const std::filesystem::path& path, std::string underlying = {}) {
    return {error, std::move(message), path, std::move(underlying), false};
}

PlatformShellResult default_open(const std::filesystem::path& path) {
#ifdef _WIN32
    const auto result = reinterpret_cast<std::intptr_t>(ShellExecuteW(
        nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    if (result > 32)
        return {PlatformShellError::None, {}, path, {}, true};
    return failure(PlatformShellError::OpenFailed,
        "Windows could not open the file with its configured application",
        path, std::to_string(result));
#elif defined(__linux__)
    std::string error;
    if (platform::linux_desktop::open(path, &error))
        return {PlatformShellError::None, {}, path, {}, true};
    return failure(PlatformShellError::OpenFailed, "Cannot open file with xdg-open", path, error);
#else
    return failure(PlatformShellError::PlatformUnsupported,
        "Opening files is not implemented on this platform", path);
#endif
}

} // namespace

PlatformShell::PlatformShell(OpenOperation open, OpenOperation reveal)
    : open_(open ? std::move(open) : default_open), reveal_(std::move(reveal)) {}

PlatformShellResult PlatformShell::open_directory(const std::filesystem::path& directory) const {
    std::error_code error;
    if (!directory.is_absolute() || directory != directory.lexically_normal() ||
        !std::filesystem::is_directory(directory, error))
        return failure(PlatformShellError::PathMissing, "Directory does not exist or path is invalid", directory);
    return open_(directory);
}

PlatformShellResult PlatformShell::reveal(const std::filesystem::path& path) const {
    std::error_code error;
    if (!path.is_absolute() || path != path.lexically_normal() || !std::filesystem::exists(path, error))
        return failure(PlatformShellError::PathMissing, "Path does not exist or is invalid", path);
    if (reveal_) return reveal_(path);
    if (std::filesystem::is_directory(path, error)) return open_directory(path);
#ifdef _WIN32
    const auto parameters = L"/select,\"" + path.wstring() + L"\"";
    const auto result = reinterpret_cast<std::intptr_t>(ShellExecuteW(
        nullptr, L"open", L"explorer.exe", parameters.c_str(), nullptr, SW_SHOWNORMAL));
    if (result > 32) return {PlatformShellError::None, {}, path, {}, true};
    return failure(PlatformShellError::OpenFailed, "Cannot reveal file in Explorer", path, std::to_string(result));
#elif defined(__linux__)
    return default_open(std::filesystem::is_directory(path) ? path : path.parent_path());
#else
    return failure(PlatformShellError::PlatformUnsupported, "Reveal is not implemented on this platform", path);
#endif
}

PlatformShellResult PlatformShell::open_file(
    const std::filesystem::path& file) const {
    if (!file.is_absolute())
        return failure(PlatformShellError::PathNotAbsolute,
            "File path must be absolute", file);
    if (file != file.lexically_normal())
        return failure(PlatformShellError::PathNotNormalized,
            "File path must be normalized", file);
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error))
        return failure(PlatformShellError::PathMissing,
            "File does not exist", file, error.message());
    return open_(file);
}

} // namespace sentwin::core
