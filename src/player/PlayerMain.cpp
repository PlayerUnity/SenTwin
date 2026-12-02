#include "PlayerRuntimeContext.h"
#include "PlayerClearWindow.h"
#include "PlayerSceneSession.h"
#include "../core/Log.h"
#include "../core/Utf8Path.h"
#include "BuildVersion.h"
#include <iostream>
#include <spdlog/sinks/stdout_color_sinks.h>
#define NOMINMAX
#include <windows.h>

namespace {
class NativeDependencies {
public:
    ~NativeDependencies() { for (auto it = modules_.rbegin(); it != modules_.rend(); ++it) FreeLibrary(*it); }
    void load(const sentwin::player::PlayerRuntimeContext& context) {
        // Never allow CWD/PATH to supply a different DLL. Native imports are
        // delay-loaded, so missing bundled dependencies can be diagnosed here.
        if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32))
            throw std::runtime_error("Cannot establish safe native library search paths.");
        modules_.reserve(context.runtime_dependencies.size());
        for (const auto& path : context.runtime_dependencies) {
            const auto module = LoadLibraryExW(path.c_str(), nullptr,
                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!module) throw std::runtime_error("A bundled native dependency cannot be loaded (wrong architecture, damaged file, or missing Windows runtime): " + sentwin::core::path_to_utf8(path) + "; Windows error=" + std::to_string(GetLastError()));
            modules_.push_back(module);
        }
    }
private:
    std::vector<HMODULE> modules_;
};
struct ConsoleLogLifetime { ~ConsoleLogLifetime() { Log::shutdown(); } };
}
int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    try {
        std::vector<std::wstring> arguments;
        for (int i = 1; i < argc; ++i) arguments.emplace_back(argv[i]);
        sentwin::player::PlayerCommandLine command;
        auto result = sentwin::player::parse_player_command_line(arguments, command);
        if (result.success() && command.help) {
            std::cout << "SenTwinPlayer (Windows x64)\n"
                "Usage: SenTwinPlayer.exe [--build-output <absolute directory>]\n"
                "       SenTwinPlayer.exe --help\n       SenTwinPlayer.exe --version\n"
                "Default content: PlayerManifest.json and Data beside the executable.\n"
                "--build-output explicitly selects development content, never native DLLs.\n";
            return 0;
        }
        if (result.success() && command.version) {
            std::cout << "SenTwinPlayer " << sentwin::build::EngineVersion << " (Windows x64)\n";
            return 0;
        }
        sentwin::player::PlayerRuntimeContext context;
        if (result.success()) result = sentwin::player::resolve_player_runtime_context(
            sentwin::player::player_executable_path(), command, context);
        if (!result.success()) {
            std::cerr << "SenTwinPlayer startup error [" << sentwin::player::player_startup_status_name(result.status)
                << "]: " << result.message << '\n';
            return static_cast<int>(result.status) + 1;
        }
        const auto user_root = sentwin::player::player_user_data_root(context);
        const auto log_root = context.scene_mode
            ? sentwin::player::make_player_data_context(context, user_root).logs_root : user_root / "Logs";
        NativeDependencies dependencies;
        dependencies.load(context);
        Log::init(log_root, "SenTwinPlayer", false);
        ConsoleLogLifetime logging;
        sentwin::player::PlayerSceneSession session;
        if (context.scene_mode) {
            result = session.load(context, user_root);
            if (!result.success()) {
                std::cerr << "SenTwinPlayer Scene error [" << sentwin::player::player_startup_status_name(result.status) << "]: " << result.message << '\n';
                return static_cast<int>(result.status) + 1;
            }
            std::cout << "Startup Scene loaded by UUID; objects=" << session.object_count() << ". Initializing standalone Vulkan Scene renderer.\n";
        }
        sentwin::player::run_player_clear_window(context, context.scene_mode ? &session : nullptr);
        return 0;
    } catch (const std::exception& exception) {
        std::cerr << "SenTwinPlayer startup/runtime error: " << exception.what() << '\n';
        return 1;
    }
}
