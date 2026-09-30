#include "PlatformShell.h"

#include <utility>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#endif

namespace nexus::core {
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
#else
    return failure(PlatformShellError::PlatformUnsupported,
        "Opening files is not implemented on this platform", path);
#endif
}

} // namespace

PlatformShell::PlatformShell(OpenOperation open)
    : open_(open ? std::move(open) : default_open) {}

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

} // namespace nexus::core
