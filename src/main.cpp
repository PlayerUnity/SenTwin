#include "core/Log.h"
#include "VulkanApp.h"

#include <exception>
#include <filesystem>
#include <iostream>

namespace {

std::filesystem::path executable_directory(const char* executable_path) {
    std::error_code error;
    const auto absolute_path = std::filesystem::absolute(executable_path, error);
    if (error) {
        return std::filesystem::current_path();
    }

    const auto canonical_path =
        std::filesystem::weakly_canonical(absolute_path, error);
    return (error ? absolute_path : canonical_path).parent_path();
}

bool is_portable_runtime_root(const std::filesystem::path& path) {
    return std::filesystem::exists(path / "assets" / "editor") &&
           std::filesystem::exists(path / "shaders" / "mesh.vert.spv") &&
           std::filesystem::exists(path / "shaders" / "mesh.frag.spv");
}

std::filesystem::path select_runtime_root(const char* executable_path) {
    const auto executable_root = executable_directory(executable_path);
    if (is_portable_runtime_root(executable_root)) {
        return executable_root;
    }

#ifdef NEXUS_DEVELOPMENT_ROOT
    const std::filesystem::path development_root = NEXUS_DEVELOPMENT_ROOT;
    if (std::filesystem::exists(development_root / "assets")) {
        return development_root;
    }
#endif

    return executable_root;
}

}  // namespace

int main(int argc, char** argv) {
    const char* executable_path =
        argc > 0 && argv != nullptr && argv[0] != nullptr
            ? argv[0]
            : "NexusEditor.exe";
    const auto runtime_root = select_runtime_root(executable_path);

    try {
        std::filesystem::current_path(runtime_root);
        std::filesystem::create_directories("Library/Artifacts");
        std::filesystem::create_directories("logs");
    }
    catch (const std::exception& error) {
        std::cerr << "Cannot initialize Nexus runtime root '"
                  << runtime_root.string()
                  << "': " << error.what() << '\n';
        return 1;
    }

    Log::init();

    try {
        VulkanApp app;
        app.run();
        Log::shutdown();
        return 0;
    }
    catch (const std::exception& error) {
        NEXUS_ERROR("Fatal error: {}", error.what());
        Log::shutdown();
        return 1;
    }
}
