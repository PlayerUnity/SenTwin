#include "HubApplication.h"
#include "HubPlatform.h"

#include "../core/EditorRuntimeContext.h"
#include "../core/HubUserDataContext.h"

#include <array>
#include <filesystem>
#include <iostream>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif
#ifdef __linux__
#include <unistd.h>
#endif
#ifdef SENTWIN_DEVELOPMENT_BUILD_TYPE
    const std::string development_build_type = SENTWIN_DEVELOPMENT_BUILD_TYPE;
#else
    const std::string development_build_type;
#endif

namespace {

std::filesystem::path executable_path(
    int argc = 0, char** argv = nullptr) {
#ifdef __linux__
    std::error_code error;
    const auto executable = std::filesystem::read_symlink("/proc/self/exe", error);
    if (!error && executable.is_absolute()) return executable;
#endif
#ifdef _WIN32
    std::array<wchar_t, 32768> buffer{};
    const DWORD length = GetModuleFileNameW(
        nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length > 0 && length < buffer.size())
        return std::filesystem::path(buffer.data(), buffer.data() + length);
#endif
    if (argc > 0 && argv != nullptr && argv[0] != nullptr)
        return std::filesystem::absolute(argv[0]);
    return std::filesystem::absolute("SenTwinHub.exe");
}

} // namespace

int run_hub(int argc = 0, char** argv = nullptr) {
    const auto executable = executable_path(argc, argv).lexically_normal();
#ifdef SENTWIN_DEVELOPMENT_ROOT
    const std::filesystem::path development_root = SENTWIN_DEVELOPMENT_ROOT;
#else
    const std::filesystem::path development_root;
#endif
#ifdef SENTWIN_DEVELOPMENT_SHADER_DIR
    const std::filesystem::path development_shader_root =
        SENTWIN_DEVELOPMENT_SHADER_DIR;
#else
    const std::filesystem::path development_shader_root;
#endif
#ifdef SENTWIN_DEVELOPMENT_EDITOR_EXECUTABLE
    const std::filesystem::path development_editor_executable =
        SENTWIN_DEVELOPMENT_EDITOR_EXECUTABLE;
#else
    const std::filesystem::path development_editor_executable;
#endif
    sentwin::hub::HubApplicationOptions options;
    options.hub_executable = executable;
    options.user_data = sentwin::core::HubUserDataContext::discover();
    options.development_root = development_root;
    options.development_shader_root = development_shader_root;
    options.development_editor_executable = development_editor_executable;
    options.development_build_type = development_build_type;
    sentwin::hub::GlfwHubPlatform platform;
    sentwin::hub::HubApplication application(std::move(options), platform);
    return application.run();
}

#ifdef _WIN32
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    return run_hub();
}
#else
int main(int argc, char** argv) {
    return run_hub(argc, argv);
}
#endif
