#include "HubPlatformShell.h"

#include "../core/Utf8Path.h"
#include "../platform/LinuxDesktop.h"

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#endif

#include <cstring>

namespace sentwin::hub {
namespace {

HubShellResult fail(HubShellError error, std::string message,
    std::filesystem::path path = {}, std::string detail = {}) {
    return {error, std::move(message), std::move(path),
        std::move(detail), false};
}

HubShellResult default_reveal(const std::filesystem::path& path) {
#ifdef _WIN32
    PIDLIST_ABSOLUTE item = nullptr;
    SFGAOF attributes = 0;
    const HRESULT parsed = SHParseDisplayName(
        path.c_str(), nullptr, &item, 0, &attributes);
    if (FAILED(parsed) || item == nullptr)
        return fail(HubShellError::ExplorerFailed,
            "Windows could not resolve the Project file", path,
            std::to_string(static_cast<unsigned long>(parsed)));
    const HRESULT opened = SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
    CoTaskMemFree(item);
    if (SUCCEEDED(opened))
        return {HubShellError::None, {}, path, {}, true};
    return fail(HubShellError::ExplorerFailed,
        "Windows Explorer could not locate the Project file", path,
        std::to_string(static_cast<unsigned long>(opened)));
#elif defined(__linux__)
    std::string error;
    if (platform::linux_desktop::open(path.parent_path(), &error))
        return {HubShellError::None, {}, path, {}, true};
    return fail(HubShellError::ExplorerFailed, "Cannot open project directory", path, error);
#else
    return fail(HubShellError::PlatformUnsupported,
        "Opening the system file manager is not implemented on this platform",
        path);
#endif
}

HubShellResult default_copy(const std::filesystem::path& path) {
#ifdef _WIN32
    const std::wstring text = path.wstring();
    if (OpenClipboard(nullptr) == FALSE)
        return fail(HubShellError::ClipboardFailed,
            "Cannot open the Windows clipboard", path,
            std::to_string(GetLastError()));
    struct ClipboardGuard {
        ~ClipboardGuard() { CloseClipboard(); }
    } guard;
    if (EmptyClipboard() == FALSE)
        return fail(HubShellError::ClipboardFailed,
            "Cannot clear the Windows clipboard", path,
            std::to_string(GetLastError()));
    const SIZE_T bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (memory == nullptr)
        return fail(HubShellError::ClipboardFailed,
            "Cannot allocate clipboard memory", path,
            std::to_string(GetLastError()));
    void* destination = GlobalLock(memory);
    if (destination == nullptr) {
        GlobalFree(memory);
        return fail(HubShellError::ClipboardFailed,
            "Cannot lock clipboard memory", path,
            std::to_string(GetLastError()));
    }
    std::memcpy(destination, text.c_str(), bytes);
    GlobalUnlock(memory);
    if (SetClipboardData(CF_UNICODETEXT, memory) == nullptr) {
        GlobalFree(memory);
        return fail(HubShellError::ClipboardFailed,
            "Cannot write the Project path to the clipboard", path,
            std::to_string(GetLastError()));
    }
    return {HubShellError::None, {}, path, {}, true};
#elif defined(__linux__)
    std::string error;
    if (platform::linux_desktop::copy(core::path_to_utf8(path), &error))
        return {HubShellError::None, {}, path, {}, true};
    return fail(HubShellError::ClipboardFailed, "Cannot copy project path", path, error);
#else
    return fail(HubShellError::PlatformUnsupported,
        "Copying paths to the system clipboard is not implemented on this platform",
        path);
#endif
}

HubShellResult default_open(const std::filesystem::path& path) {
#ifdef _WIN32
    const auto result = reinterpret_cast<intptr_t>(ShellExecuteW(
        nullptr, L"open", path.c_str(), nullptr, path.parent_path().c_str(),
        SW_SHOWNORMAL));
    if (result > 32)
        return {HubShellError::None, {}, path, {}, true};
    return fail(HubShellError::OpenFailed,
        "Windows could not open the Hub log", path, std::to_string(result));
#elif defined(__linux__)
    std::string error;
    if (platform::linux_desktop::open(path, &error))
        return {HubShellError::None, {}, path, {}, true};
    return fail(HubShellError::OpenFailed, "Cannot open file", path, error);
#else
    return fail(HubShellError::PlatformUnsupported,
        "Opening files is not implemented on this platform", path);
#endif
}

} // namespace

HubPlatformShell::HubPlatformShell(
    RevealOperation reveal, CopyOperation copy, OpenOperation open)
    : reveal_(reveal ? std::move(reveal) : default_reveal),
      copy_(copy ? std::move(copy) : default_copy),
      open_(open ? std::move(open) : default_open) {}

HubShellResult HubPlatformShell::validate_project_path(
    const std::filesystem::path& project_file) {
    if (!project_file.is_absolute())
        return fail(HubShellError::PathNotAbsolute,
            "Project path must be absolute", project_file);
    if (project_file != project_file.lexically_normal())
        return fail(HubShellError::PathNotNormalized,
            "Project path must be normalized", project_file);
    if (project_file.extension() != ".project")
        return fail(HubShellError::NotProjectFile,
            "Path must identify a .project file", project_file);
    std::error_code error;
    if (!std::filesystem::is_regular_file(project_file, error))
        return fail(HubShellError::PathMissing,
            "Project file does not exist", project_file, error.message());
    return {HubShellError::None, {}, project_file, {}, true};
}

HubShellResult HubPlatformShell::reveal_project_file(
    const std::filesystem::path& project_file) const {
    const auto validation = validate_project_path(project_file);
    return validation.success ? reveal_(project_file) : validation;
}

HubShellResult HubPlatformShell::reveal_file(
    const std::filesystem::path& file) const {
    if (!file.is_absolute() || file != file.lexically_normal())
        return fail(HubShellError::PathNotAbsolute,
            "File path must be a normalized absolute path", file);
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error))
        return fail(HubShellError::PathMissing,
            "File does not exist", file, error.message());
    return reveal_(file);
}

HubShellResult HubPlatformShell::open_file(
    const std::filesystem::path& file) const {
    if (!file.is_absolute() || file != file.lexically_normal())
        return fail(HubShellError::PathNotAbsolute,
            "File path must be a normalized absolute path", file);
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error))
        return fail(HubShellError::PathMissing,
            "File does not exist", file, error.message());
    return open_(file);
}

HubShellResult HubPlatformShell::copy_project_path(
    const std::filesystem::path& project_file) const {
    const auto validation = validate_project_path(project_file);
    return validation.success ? copy_(project_file) : validation;
}

const char* hub_shell_error_name(HubShellError error) {
    switch (error) {
    case HubShellError::None: return "None";
    case HubShellError::PathNotAbsolute: return "PathNotAbsolute";
    case HubShellError::PathNotNormalized: return "PathNotNormalized";
    case HubShellError::PathMissing: return "PathMissing";
    case HubShellError::NotProjectFile: return "NotProjectFile";
    case HubShellError::PlatformUnsupported: return "PlatformUnsupported";
    case HubShellError::ExplorerFailed: return "ExplorerFailed";
    case HubShellError::OpenFailed: return "OpenFailed";
    case HubShellError::ClipboardFailed: return "ClipboardFailed";
    }
    return "Unknown";
}

} // namespace sentwin::hub
