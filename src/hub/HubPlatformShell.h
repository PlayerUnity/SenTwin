#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace sentwin::hub {

enum class HubShellError : uint8_t {
    None,
    PathNotAbsolute,
    PathNotNormalized,
    PathMissing,
    NotProjectFile,
    PlatformUnsupported,
    ExplorerFailed,
    OpenFailed,
    ClipboardFailed,
};

struct HubShellResult {
    HubShellError error = HubShellError::None;
    std::string message;
    std::filesystem::path related_path;
    std::string underlying_error;
    bool success = false;
};

class HubPlatformShell {
public:
    using RevealOperation = std::function<HubShellResult(
        const std::filesystem::path&)>;
    using CopyOperation = std::function<HubShellResult(
        const std::filesystem::path&)>;
    using OpenOperation = std::function<HubShellResult(
        const std::filesystem::path&)>;

    HubPlatformShell(RevealOperation reveal = {}, CopyOperation copy = {},
        OpenOperation open = {});
    HubShellResult reveal_project_file(
        const std::filesystem::path& project_file) const;
    HubShellResult reveal_file(const std::filesystem::path& file) const;
    HubShellResult open_file(const std::filesystem::path& file) const;
    HubShellResult copy_project_path(
        const std::filesystem::path& project_file) const;

    static HubShellResult validate_project_path(
        const std::filesystem::path& project_file);

private:
    RevealOperation reveal_;
    CopyOperation copy_;
    OpenOperation open_;
};

const char* hub_shell_error_name(HubShellError error);

} // namespace sentwin::hub
