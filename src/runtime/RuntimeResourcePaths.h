#pragma once

#include <filesystem>

namespace sentwin::runtime {

// Host-resolved, value-only paths shared by Editor and Player. No discovery,
// user data, compiler, theme, icon, Hub, or working-directory fallback here.
struct RuntimeResourcePaths {
    std::filesystem::path installation_root;
    std::filesystem::path shader_root;
    std::filesystem::path font_root;
    std::filesystem::path builtin_resource_root;
    std::filesystem::path dotnet_root;
    std::filesystem::path hostfxr_path;
    std::filesystem::path managed_assemblies_root;
    std::filesystem::path script_host_assembly;
    std::filesystem::path script_host_runtime_config;
    // Explicit development policy; a packaged Player leaves this empty.
    std::filesystem::path development_cjk_fallback;
};

} // namespace sentwin::runtime
