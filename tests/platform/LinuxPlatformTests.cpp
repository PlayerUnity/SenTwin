#include "platform/LinuxDesktop.h"
#include "platform/LinuxFileOperations.h"
#include "platform/LinuxSha256.h"
#include "core/HubUserDataContext.h"
#include "core/EditorUserDataContext.h"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
struct Environment {
    std::string name;
    std::optional<std::string> value;
    explicit Environment(const char* key) : name(key) {
        if (const auto* current = std::getenv(key)) value = current;
    }
    ~Environment() { if (value) setenv(name.c_str(), value->c_str(), 1); else unsetenv(name.c_str()); }
};
struct Directory {
    fs::path path = fs::temp_directory_path() / fs::u8path("sentwin-linux-中文 空格-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Directory() { fs::create_directory(path); }
    ~Directory() { std::error_code error; fs::remove_all(path, error); }
};
int main() {
    try {
        Directory directory;
        sentwin::platform::LinuxSha256 empty;
        require(empty.finish() == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "Empty SHA-256 vector failed");
        const auto input = directory.path / "hash.txt";
        std::ofstream(input) << std::string(1000000, 'a');
        require(sentwin::platform::linux_file_sha256(input) ==
            "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", "Streaming SHA-256 vector failed");
        std::atomic_bool cancelled{true};
        bool rejected = false;
        try { sentwin::platform::linux_file_sha256(input, &cancelled); }
        catch (const std::runtime_error&) { rejected = true; }
        require(rejected, "Cancelled hashing was accepted");

        std::string result, error;
        const auto sentinel = directory.path / "must-not-exist";
        const std::string literal = "中文 空格; $(touch '" + sentinel.string() + "')\n";
        require(sentwin::platform::linux_desktop::run({"/usr/bin/printf", "%s", literal}, &result, &error) == 0,
            "Cannot launch a process");
        require(result == literal && !fs::exists(sentinel), "Process arguments were interpreted by a shell or corrupted");
        require(sentwin::platform::linux_desktop::run({"/sentwin/nonexistent"}, &result, &error) != 0,
            "Missing executable was accepted");

        Environment home("HOME"), xdg("XDG_CONFIG_HOME");
        setenv("HOME", directory.path.c_str(), 1);
        unsetenv("XDG_CONFIG_HOME");
        require(sentwin::core::HubUserDataContext::discover().root == directory.path / ".config/SenTwin/Hub",
            "Hub lacks HOME fallback");
        setenv("XDG_CONFIG_HOME", "relative", 1);
        require(sentwin::core::EditorUserDataContext::discover().user_settings_root == directory.path / ".config/SenTwin/Editor",
            "Relative XDG path was accepted");
        const auto config = directory.path / "配置";
        setenv("XDG_CONFIG_HOME", config.c_str(), 1);
        require(sentwin::core::HubUserDataContext::discover().root == config / "SenTwin/Hub", "Absolute XDG path ignored");

        const auto source = directory.path / "staging", target = directory.path / "output";
        fs::create_directory(source); fs::create_directory(target);
        std::ofstream(source / "payload") << "preserve";
        std::error_code publication;
        sentwin::platform::linux_rename_no_replace(source, target, publication);
        require(publication && fs::exists(source / "payload") && fs::is_empty(target), "Publication overwrote an existing directory");
        fs::remove(target);
        sentwin::platform::linux_rename_no_replace(source, target, publication);
        require(!publication && fs::exists(target / "payload") && !fs::exists(source), "New directory publication failed");
        std::cout << "Linux platform checks passed\n";
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
