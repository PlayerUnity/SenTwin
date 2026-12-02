#include "EditorRuntimeContext.h"

#include <algorithm>
#include <vector>

namespace sentwin::core {
namespace {

std::filesystem::path normalized_absolute(const std::filesystem::path& path) {
    if (path.empty() || !path.is_absolute()) return {};
    return path.lexically_normal();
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

std::vector<unsigned int> version_parts(std::string_view value) {
    std::vector<unsigned int> result;
    unsigned int part = 0;
    bool has_digits = false;
    for (const char character : value) {
        if (character >= '0' && character <= '9') {
            has_digits = true;
            part = part * 10u + static_cast<unsigned int>(character - '0');
        } else if (character == '.') {
            if (!has_digits) break;
            result.push_back(part);
            part = 0;
            has_digits = false;
        } else {
            break;
        }
    }
    if (has_digits) result.push_back(part);
    return result;
}

std::filesystem::path find_hostfxr(
    const std::filesystem::path& dotnet_root) {
    if (dotnet_root.empty()) return {};
#ifdef _WIN32
    constexpr auto hostfxr_filename = "hostfxr.dll";
#elif defined(__APPLE__)
    constexpr auto hostfxr_filename = "libhostfxr.dylib";
#else
    constexpr auto hostfxr_filename = "libhostfxr.so";
#endif
    const auto fxr_root = dotnet_root / "host" / "fxr";
    std::filesystem::path best;
    std::vector<unsigned int> best_version;
    std::error_code error;
    for (std::filesystem::directory_iterator iterator(fxr_root, error), end;
         !error && iterator != end; iterator.increment(error)) {
        if (!iterator->is_directory(error)) continue;
        const auto candidate = iterator->path() / hostfxr_filename;
        if (!std::filesystem::is_regular_file(candidate, error)) continue;
        const auto version = version_parts(
            iterator->path().filename().string());
        if (best.empty() || std::lexicographical_compare(
                best_version.begin(), best_version.end(),
                version.begin(), version.end())) {
            best = candidate;
            best_version = version;
        }
    }
    if (!best.empty()) return best.lexically_normal();
    return (fxr_root / hostfxr_filename).lexically_normal();
}

} // namespace

EditorRuntimeContext EditorRuntimeContext::discover(
    const std::filesystem::path& executable_path,
    const std::filesystem::path& development_root,
    const std::filesystem::path& development_shader_root,
    const std::filesystem::path& development_dotnet_root,
    const std::filesystem::path& development_managed_assemblies_root,
    const std::filesystem::path& development_script_compiler) {
    EditorRuntimeContext result;
    result.installation_root = normalized_absolute(
        executable_path.has_filename()
            ? executable_path.parent_path()
            : executable_path);

    const bool portable = has_portable_resources(result.installation_root);
    if (portable) {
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

    if (!portable && !development_managed_assemblies_root.empty()) {
        result.dotnet_root = normalized_absolute(development_dotnet_root);
        result.managed_assemblies_root =
            normalized_absolute(development_managed_assemblies_root);
        result.script_compiler_executable =
            normalized_absolute(development_script_compiler);
    } else {
        result.dotnet_root =
            (result.installation_root / "Runtime" / "dotnet").lexically_normal();
        result.managed_assemblies_root =
            (result.installation_root / "Managed").lexically_normal();
#ifdef _WIN32
        result.script_compiler_executable =
            (result.installation_root / "Tools" / "SenTwin.ScriptCompiler" /
                "SenTwin.ScriptCompiler.exe").lexically_normal();
#else
        result.script_compiler_executable =
            (result.installation_root / "Tools" / "SenTwin.ScriptCompiler" /
                "SenTwin.ScriptCompiler").lexically_normal();
#endif
    }
    result.hostfxr_path = find_hostfxr(result.dotnet_root);
    result.script_host_assembly =
        (result.managed_assemblies_root / "SenTwin.ScriptHost.dll").lexically_normal();
    result.script_host_runtime_config =
        (result.managed_assemblies_root /
            "SenTwin.ScriptHost.runtimeconfig.json").lexically_normal();

    result.editor_resources_root =
        normalized_absolute(result.editor_resources_root);
    result.shader_root = normalized_absolute(result.shader_root);
    result.font_root = result.editor_resources_root / "fonts";
    result.icon_root = result.editor_resources_root / "icons";
    result.theme_resource_root = result.editor_resources_root / "themes";
    result.builtin_resource_root = result.editor_resources_root / "builtin";
    result.template_root = normalized_absolute(result.template_root);
    result.dotnet_root = normalized_absolute(result.dotnet_root);
    result.hostfxr_path = normalized_absolute(result.hostfxr_path);
    result.managed_assemblies_root =
        normalized_absolute(result.managed_assemblies_root);
    result.script_host_assembly =
        normalized_absolute(result.script_host_assembly);
    result.script_host_runtime_config =
        normalized_absolute(result.script_host_runtime_config);
    result.script_compiler_executable =
        normalized_absolute(result.script_compiler_executable);
    return result;
}

bool EditorRuntimeContext::valid(std::string* error) const {
    if (installation_root.empty() || editor_resources_root.empty() ||
        shader_root.empty() || font_root.empty() || icon_root.empty() ||
        theme_resource_root.empty() || builtin_resource_root.empty() ||
        template_root.empty() || dotnet_root.empty() || hostfxr_path.empty() ||
        managed_assemblies_root.empty() || script_host_assembly.empty() ||
        script_host_runtime_config.empty() ||
        script_compiler_executable.empty() ||
        !installation_root.is_absolute() ||
        !editor_resources_root.is_absolute() || !shader_root.is_absolute() ||
        !font_root.is_absolute() || !icon_root.is_absolute() ||
        !theme_resource_root.is_absolute() ||
        !builtin_resource_root.is_absolute() ||
        !template_root.is_absolute() || !dotnet_root.is_absolute() ||
        !hostfxr_path.is_absolute() ||
        !managed_assemblies_root.is_absolute() ||
        !script_host_assembly.is_absolute() ||
        !script_host_runtime_config.is_absolute() ||
        !script_compiler_executable.is_absolute()) {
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
    if (!std::filesystem::is_directory(dotnet_root)) {
        if (error) *error = ".NET root directory does not exist";
        return false;
    }
    if (!std::filesystem::is_directory(managed_assemblies_root)) {
        if (error) *error = "Managed assemblies directory does not exist";
        return false;
    }
    if (!std::filesystem::is_directory(
            script_compiler_executable.parent_path())) {
        if (error) *error = "Script compiler directory does not exist";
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
    if (!std::filesystem::is_regular_file(hostfxr_path)) {
        if (error) *error = "Required hostfxr is missing: " +
            hostfxr_path.string();
        return false;
    }
    if (!std::filesystem::is_regular_file(script_host_assembly)) {
        if (error) *error = "Required Script Host assembly is missing: " +
            script_host_assembly.string();
        return false;
    }
    if (!std::filesystem::is_regular_file(script_host_runtime_config)) {
        if (error) *error = "Required Script Host runtime config is missing: " +
            script_host_runtime_config.string();
        return false;
    }
    if (!std::filesystem::is_regular_file(script_compiler_executable)) {
        if (error) *error = "Required Script Compiler executable is missing: " +
            script_compiler_executable.string();
        return false;
    }
    return true;
}

} // namespace sentwin::core
