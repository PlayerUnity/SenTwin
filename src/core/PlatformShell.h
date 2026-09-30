#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace nexus::core {

enum class PlatformShellError : std::uint8_t {
    None,
    PathNotAbsolute,
    PathNotNormalized,
    PathMissing,
    PlatformUnsupported,
    OpenFailed,
};

struct PlatformShellResult {
    PlatformShellError error = PlatformShellError::None;
    std::string message;
    std::filesystem::path related_path;
    std::string underlying_error;
    bool success = false;
};

class PlatformShell {
public:
    using OpenOperation = std::function<PlatformShellResult(
        const std::filesystem::path&)>;

    explicit PlatformShell(OpenOperation open = {});
    PlatformShellResult open_file(const std::filesystem::path& file) const;

private:
    OpenOperation open_;
};

} // namespace nexus::core
