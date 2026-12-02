#include "../../src/core/PlatformShell.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}
} // namespace

int main() {
    bool passed = true;
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = std::filesystem::temp_directory_path() /
        ("sentwin-platform-shell-" + std::to_string(nonce));
    std::filesystem::create_directories(root);
    const auto script = root / std::filesystem::path(L"玩家行为.cs");
    std::ofstream(script).put('x');

    std::filesystem::path opened;
    sentwin::core::PlatformShell shell([&](const std::filesystem::path& path) {
        opened = path;
        return sentwin::core::PlatformShellResult{
            sentwin::core::PlatformShellError::None, {}, path, {}, true};
    });
    const auto result = shell.open_file(script.lexically_normal());
    passed &= require(result.success && opened == script,
        "PlatformShell did not dispatch the UTF-8 C# Script to the configured application");
    passed &= require(!shell.open_file(root / "Missing.cs").success,
        "PlatformShell accepted a missing Script path");
    passed &= require(!shell.open_file("relative.cs").success,
        "PlatformShell accepted a relative Script path");
    passed &= require(shell.open_directory(root).success && opened == root,
        "Directory shell open did not preserve target");
    sentwin::core::PlatformShell reveal_shell({}, [&](const auto& path) {
        opened = path;
        return sentwin::core::PlatformShellResult{sentwin::core::PlatformShellError::None, {}, path, {}, true};
    });
    passed &= require(reveal_shell.reveal(script).success && opened == script,
        "Reveal must target the actual right-click file");
    passed &= require(!reveal_shell.reveal(root/"missing").success &&
        !reveal_shell.open_directory(script).success, "Invalid Explorer targets were accepted");

    std::error_code error;
    std::filesystem::remove_all(root, error);
    return passed ? 0 : 1;
}
