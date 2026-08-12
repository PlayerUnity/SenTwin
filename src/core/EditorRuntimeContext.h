#pragma once

#include <filesystem>
#include <string>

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

    static EditorRuntimeContext discover(
        const std::filesystem::path& executable_path,
        const std::filesystem::path& development_root = {},
        const std::filesystem::path& development_shader_root = {});

    bool valid(std::string* error = nullptr) const;
    bool required_resources_available(std::string* error = nullptr) const;
};

} // namespace nexus::core
