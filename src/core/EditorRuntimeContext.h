#pragma once

#include <filesystem>
#include <string>
#include "EditorAssetIcons.h"

namespace nexus::core {

struct EditorRuntimeContext {
    std::filesystem::path installation_root;
    std::filesystem::path editor_resources_root;
    std::filesystem::path shader_root;
    std::filesystem::path font_root;
    std::filesystem::path icon_root;
    std::filesystem::path theme_resource_root;
    std::filesystem::path builtin_resource_root;
    std::filesystem::path template_root;
    std::filesystem::path dotnet_root;
    std::filesystem::path hostfxr_path;
    std::filesystem::path managed_assemblies_root;
    std::filesystem::path script_host_assembly;
    std::filesystem::path script_host_runtime_config;
    std::filesystem::path script_compiler_executable;

    static EditorRuntimeContext discover(
        const std::filesystem::path& executable_path,
        const std::filesystem::path& development_root = {},
        const std::filesystem::path& development_shader_root = {},
        const std::filesystem::path& development_dotnet_root = {},
        const std::filesystem::path& development_managed_assemblies_root = {},
        const std::filesystem::path& development_script_compiler = {});

    bool valid(std::string* error = nullptr) const;
    // Candidate only: unapproved/missing PNGs remain text placeholders. No UI file I/O.
    std::filesystem::path asset_icon_path(EditorAssetIcon icon) const {
        return icon_root / "asset-preview" /
            (std::string(editor_asset_icon(icon).name) + ".png");
    }
    bool required_resources_available(std::string* error = nullptr) const;
};

} // namespace nexus::core
