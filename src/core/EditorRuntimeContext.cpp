#include "EditorRuntimeContext.h"

namespace nexus::core {
namespace {

std::filesystem::path normalized_absolute(const std::filesystem::path& path) {
    if (path.empty()) return {};
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    return (error ? path : absolute).lexically_normal();
}

bool has_portable_resources(const std::filesystem::path& root) {
    return std::filesystem::is_directory(root / "assets" / "editor") &&
           std::filesystem::is_directory(root / "shaders") &&
           std::filesystem::is_directory(root / "Templates");
}

bool contains_regular_file_with_extension(
    const std::filesystem::path& directory, std::string_view extension) {
    std::error_code error;
    for (std::filesystem::directory_iterator iterator(directory, error), end;
         !error && iterator != end; iterator.increment(error))
        if (iterator->is_regular_file(error) &&
            iterator->path().extension() == extension)
            return true;
    return false;
}

} // namespace

EditorRuntimeContext EditorRuntimeContext::discover(
    const std::filesystem::path& executable_path,
    const std::filesystem::path& development_root,
    const std::filesystem::path& development_shader_root) {
    EditorRuntimeContext result;
    result.installation_root = normalized_absolute(
        executable_path.has_filename()
            ? executable_path.parent_path()
            : executable_path);

    if (has_portable_resources(result.installation_root)) {
        result.editor_resources_root =
            result.installation_root / "assets" / "editor";
        result.shader_root = result.installation_root / "shaders";
        result.template_root = result.installation_root / "Templates";
    } else if (!development_root.empty()) {
        const auto source_root = normalized_absolute(development_root);
        result.editor_resources_root = source_root / "assets" / "editor";
        result.shader_root = development_shader_root.empty()
            ? source_root / "build" / "shaders"
            : normalized_absolute(development_shader_root);
        result.template_root = source_root / "Templates";
    } else {
        // Packaged builds never fall back to the process working directory.
        // Keep installation-relative candidates so validation reports the
        // missing deployment resource directly.
        result.editor_resources_root =
            result.installation_root / "assets" / "editor";
        result.shader_root = result.installation_root / "shaders";
        result.template_root = result.installation_root / "Templates";
    }

    result.editor_resources_root = result.editor_resources_root.lexically_normal();
    result.shader_root = result.shader_root.lexically_normal();
    result.font_root = result.editor_resources_root / "fonts";
    result.icon_root = result.editor_resources_root / "icons";
    result.theme_resource_root = result.editor_resources_root / "themes";
    result.builtin_resource_root = result.editor_resources_root / "builtin";
    result.template_root = result.template_root.lexically_normal();
    return result;
}

bool EditorRuntimeContext::valid(std::string* error) const {
    if (installation_root.empty() || editor_resources_root.empty() ||
        shader_root.empty() || font_root.empty() || icon_root.empty() ||
        theme_resource_root.empty() || builtin_resource_root.empty() ||
        template_root.empty() || !installation_root.is_absolute() ||
        !editor_resources_root.is_absolute() || !shader_root.is_absolute() ||
        !font_root.is_absolute() || !icon_root.is_absolute() ||
        !theme_resource_root.is_absolute() ||
        !builtin_resource_root.is_absolute() ||
        !template_root.is_absolute()) {
        if (error) *error = "Editor runtime paths are incomplete";
        return false;
    }
    if (!std::filesystem::is_directory(editor_resources_root)) {
        if (error) *error = "Editor resources directory does not exist";
        return false;
    }
    if (!std::filesystem::is_directory(shader_root)) {
        if (error) *error = "Shader directory does not exist";
        return false;
    }
    if (!std::filesystem::is_directory(font_root)) {
        if (error) *error = "Editor font directory does not exist";
        return false;
    }
    if (!std::filesystem::is_directory(icon_root)) {
        if (error) *error = "Editor icon directory does not exist";
        return false;
    }
    if (!std::filesystem::is_directory(template_root)) {
        if (error) *error = "Project template directory does not exist";
        return false;
    }
    return true;
}

bool EditorRuntimeContext::required_resources_available(
    std::string* error) const {
    if (!valid(error)) return false;
    for (const auto* shader : {"mesh.vert.spv", "mesh.frag.spv",
             "hiz_build.comp.spv", "occlusion_cull.comp.spv"}) {
        if (!std::filesystem::is_regular_file(shader_root / shader)) {
            if (error) *error = "Required Editor shader is missing: " +
                (shader_root / shader).string();
            return false;
        }
    }
    if (!contains_regular_file_with_extension(font_root, ".otf") &&
        !contains_regular_file_with_extension(font_root, ".ttf")) {
        if (error) *error = "Editor font directory contains no usable font";
        return false;
    }
    if (!contains_regular_file_with_extension(icon_root, ".ico") &&
        !contains_regular_file_with_extension(icon_root, ".png")) {
        if (error) *error = "Editor icon directory contains no usable icon";
        return false;
    }
    if (!std::filesystem::is_regular_file(
            template_root / "Empty" / "Template.json")) {
        if (error) *error = "Required Empty Project template is missing";
        return false;
    }
    return true;
}

} // namespace nexus::core
