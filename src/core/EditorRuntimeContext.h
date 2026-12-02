#pragma once

#include <filesystem>
#include <string>
#include "EditorAssetIcons.h"
#include "../runtime/RuntimeResourcePaths.h"

namespace sentwin::core {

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
    sentwin::runtime::RuntimeResourcePaths runtime_resources() const {
        sentwin::runtime::RuntimeResourcePaths result;
        result.installation_root = installation_root;
        result.shader_root = shader_root;
        result.font_root = font_root;
        result.builtin_resource_root = builtin_resource_root;
        result.dotnet_root = dotnet_root;
        result.hostfxr_path = hostfxr_path;
        result.managed_assemblies_root = managed_assemblies_root;
        result.script_host_assembly = script_host_assembly;
        result.script_host_runtime_config = script_host_runtime_config;
#ifdef _WIN32
        result.development_cjk_fallback = "C:/Windows/Fonts/simhei.ttf";
#elif defined(__linux__)
        result.development_cjk_fallback = font_root.parent_path().parent_path() /
            "hub/fonts/SourceHanSansSC-Medium.otf";
#endif
        return result;
    }
    // Candidate only: unapproved/missing PNGs remain text placeholders. No UI file I/O.
    std::filesystem::path asset_icon_path(EditorAssetIcon icon) const {
        return icon_root / "asset-preview" /
            (std::string(editor_asset_icon(icon).name) + ".png");
    }
    bool required_resources_available(std::string* error = nullptr) const;
};

} // namespace sentwin::core
