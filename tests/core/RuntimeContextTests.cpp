#include "../../src/core/EditorRuntimeContext.h"
#include "../../src/core/ProjectContext.h"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void touch(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).put('\0');
}
void managed_runtime(const std::filesystem::path& root) {
#ifdef _WIN32
    touch(root / "Runtime/dotnet/host/fxr/10.0.9/hostfxr.dll");
    touch(root / "Tools/SenTwin.ScriptCompiler/SenTwin.ScriptCompiler.exe");
#elif defined(__APPLE__)
    touch(root / "Runtime/dotnet/host/fxr/10.0.9/libhostfxr.dylib");
    touch(root / "Tools/SenTwin.ScriptCompiler/SenTwin.ScriptCompiler");
#else
    touch(root / "Runtime/dotnet/host/fxr/10.0.9/libhostfxr.so");
    touch(root / "Tools/SenTwin.ScriptCompiler/SenTwin.ScriptCompiler");
#endif
    touch(root / "Managed/SenTwin.ScriptHost.dll");
    touch(root / "Managed/SenTwin.ScriptHost.runtimeconfig.json");
}
}

int main() {
    const auto source_assets = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "assets/editor";
    for (const auto* name : {"Inter-Regular.otf", "Inter-Medium.otf", "Inter-OFL.txt"})
        require(std::filesystem::is_regular_file(source_assets / "fonts" / name),
            "Editor font/notice source resource missing");
    require(std::filesystem::is_regular_file(source_assets / "icons/asset-preview/README.md"),
        "icon provenance resource missing");
    const auto root = std::filesystem::temp_directory_path() /
        std::filesystem::path(u8"SenTwin\u4e0a\u4e0b\u6587\u6d4b\u8bd5");
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "Editor/assets/editor/fonts");
    std::filesystem::create_directories(root / "Editor/assets/editor/icons");
    std::filesystem::create_directories(root / "Editor/shaders");
    std::filesystem::create_directories(root / "Editor/Templates");
    std::filesystem::create_directories(root / "Editor/Templates/Empty");
    std::ofstream(root / "Editor/assets/editor/fonts/Inter-Regular.otf").put('\0');
    std::ofstream(root / "Editor/assets/editor/icons/sentwin.ico").put('\0');
    for (const auto* shader : {"mesh.vert.spv", "mesh.frag.spv",
             "hiz_build.comp.spv", "occlusion_cull.comp.spv"})
        std::ofstream(root / "Editor/shaders" / shader).put('\0');
    std::ofstream(root / "Editor/Templates/Empty/Template.json") << "{}";
    managed_runtime(root / "Editor");

    const auto original_working_directory = std::filesystem::current_path();
    const auto unrelated_working_directory = root / u8"任意工作目录";
    std::filesystem::create_directories(unrelated_working_directory);
    std::filesystem::current_path(unrelated_working_directory);
    const auto editor = sentwin::core::EditorRuntimeContext::discover(
        root / "Editor/SenTwinEditor.exe");
    std::filesystem::current_path(original_working_directory);
    require(editor.valid(), "portable editor context must be valid");
    require(editor.required_resources_available(),
        "complete portable editor resources were not recognized");
    std::filesystem::remove(root / "Editor/shaders/mesh.vert.spv");
    require(!editor.required_resources_available(),
        "missing packaged shader was not detected");
    std::ofstream(root / "Editor/shaders/mesh.vert.spv").put('\0');
    require(editor.font_root == root / "Editor/assets/editor/fonts",
            "font root must be installation relative");
    require(editor.asset_icon_path(sentwin::core::EditorAssetIcon::Folder) ==
        editor.icon_root / "asset-preview/folder.png", "icon must be installation relative");
    require(sentwin::core::editor_asset_icon_for_extension(".nmat") ==
        sentwin::core::EditorAssetIcon::Material, "material icon mapping");
    require(sentwin::core::editor_asset_icon_for_extension(".cs") ==
        sentwin::core::EditorAssetIcon::Script, "C# Script icon mapping");
    require(sentwin::core::editor_asset_icon(sentwin::core::EditorAssetIcon::Loading).placeholder ==
        "Loading", "missing artwork must have a text fallback");
    require(editor.icon_root == root / "Editor/assets/editor/icons" &&
            editor.theme_resource_root ==
                root / "Editor/assets/editor/themes" &&
            editor.builtin_resource_root ==
                root / "Editor/assets/editor/builtin" &&
            editor.template_root == root / "Editor/Templates",
        "all editor resource roots must come from EditorRuntimeContext");
    require(editor.dotnet_root == root / "Editor/Runtime/dotnet" &&
            editor.managed_assemblies_root == root / "Editor/Managed" &&
            editor.script_host_assembly ==
                root / "Editor/Managed/SenTwin.ScriptHost.dll" &&
            editor.script_host_runtime_config ==
                root / "Editor/Managed/SenTwin.ScriptHost.runtimeconfig.json",
        "managed runtime roots must be installation relative");
#ifdef _WIN32
    require(editor.hostfxr_path ==
                root / "Editor/Runtime/dotnet/host/fxr/10.0.9/hostfxr.dll" &&
            editor.script_compiler_executable ==
                root / "Editor/Tools/SenTwin.ScriptCompiler/SenTwin.ScriptCompiler.exe",
        "managed runtime files must be installation relative");
#endif
    require(editor.installation_root.is_absolute() &&
            editor.dotnet_root.is_absolute() &&
            editor.hostfxr_path.is_absolute() &&
            editor.managed_assemblies_root.is_absolute() &&
            editor.script_host_assembly.is_absolute() &&
            editor.script_host_runtime_config.is_absolute() &&
            editor.script_compiler_executable.is_absolute(),
        "all managed runtime paths must be absolute");
    std::filesystem::remove(editor.script_host_assembly);
    require(editor.valid(), "missing managed file must not invalidate directory layout");
    require(!editor.required_resources_available(),
        "missing Script Host assembly was not detected");
    touch(editor.script_host_assembly);

    const auto packaged_missing =
        sentwin::core::EditorRuntimeContext::discover(
            root / "Packaged/SenTwinEditor.exe");
    require(packaged_missing.editor_resources_root ==
                root / "Packaged/assets/editor" &&
            packaged_missing.shader_root == root / "Packaged/shaders" &&
            packaged_missing.template_root == root / "Packaged/Templates" &&
            !packaged_missing.valid(),
        "packaged runtime must not fall back to the current working directory");

    const auto development = root / u8"开发兼容 输出";
    std::filesystem::create_directories(development / "assets/editor/fonts");
    std::filesystem::create_directories(development / "assets/editor/icons");
    touch(development / "assets/editor/fonts/Inter-Regular.otf");
    touch(development / "assets/editor/icons/sentwin.ico");
    touch(development / "Templates/Empty/Template.json");
    const auto development_shader_root = development / "build/shaders";
    for (const auto* shader : {"mesh.vert.spv", "mesh.frag.spv",
             "hiz_build.comp.spv", "occlusion_cull.comp.spv"})
        touch(development_shader_root / shader);
    const auto development_dotnet_root = development / "sdk/dotnet";
#ifdef _WIN32
    touch(development_dotnet_root / "host/fxr/10.0.1/hostfxr.dll");
    touch(development_dotnet_root / "host/fxr/10.0.10/hostfxr.dll");
#elif defined(__APPLE__)
    touch(development_dotnet_root / "host/fxr/10.0.10/libhostfxr.dylib");
#else
    touch(development_dotnet_root / "host/fxr/10.0.10/libhostfxr.so");
#endif
    const auto development_managed_root = development /
        "managed/SenTwin.ScriptHost/bin/Debug/net10.0";
    touch(development_managed_root / "SenTwin.ScriptHost.dll");
    touch(development_managed_root / "SenTwin.ScriptHost.runtimeconfig.json");
#ifdef _WIN32
    const auto development_compiler = development /
        "tools/SenTwin.ScriptCompiler/bin/Debug/net10.0/SenTwin.ScriptCompiler.exe";
#else
    const auto development_compiler = development /
        "tools/SenTwin.ScriptCompiler/bin/Debug/net10.0/SenTwin.ScriptCompiler";
#endif
    touch(development_compiler);
    const auto development_context =
        sentwin::core::EditorRuntimeContext::discover(
            root / "LooseEditor/SenTwinEditor.exe", development,
            development_shader_root, development_dotnet_root,
            development_managed_root, development_compiler);
    require(development_context.dotnet_root == development_dotnet_root &&
            development_context.managed_assemblies_root ==
                development_managed_root &&
            development_context.script_compiler_executable ==
                development_compiler,
        "development managed output injection was not preserved");
    require(development_context.valid() &&
            development_context.required_resources_available(),
        "complete development compatibility paths were not accepted");
    const auto installed_with_development_paths =
        sentwin::core::EditorRuntimeContext::discover(
            root / "Editor/SenTwinEditor.exe", development,
            development_shader_root, development_dotnet_root,
            development_managed_root, development_compiler);
    require(installed_with_development_paths.editor_resources_root == editor.editor_resources_root &&
            installed_with_development_paths.shader_root == editor.shader_root &&
            installed_with_development_paths.dotnet_root == editor.dotnet_root &&
            installed_with_development_paths.managed_assemblies_root == editor.managed_assemblies_root &&
            installed_with_development_paths.script_compiler_executable == editor.script_compiler_executable,
        "installed Editor must not use compiled-in development resources or runtime");
    require(installed_with_development_paths.required_resources_available(),
        "installed Editor with development paths must remain self-contained");
    std::filesystem::remove(editor.script_host_assembly);
    const auto broken_install_with_development_paths =
        sentwin::core::EditorRuntimeContext::discover(
            root / "Editor/SenTwinEditor.exe", development,
            development_shader_root, development_dotnet_root,
            development_managed_root, development_compiler);
    require(!broken_install_with_development_paths.required_resources_available(),
        "missing installed runtime must not be masked by development output");
    touch(editor.script_host_assembly);
#ifdef _WIN32
    require(development_context.hostfxr_path ==
            development_dotnet_root / "host/fxr/10.0.10/hostfxr.dll",
        "highest available hostfxr version was not selected");
#endif

    const auto missing_directory = editor;
    std::filesystem::remove_all(missing_directory.dotnet_root);
    require(!missing_directory.valid(),
        "missing .NET root directory was not detected");
    const auto relative_context =
        sentwin::core::EditorRuntimeContext::discover("SenTwinEditor.exe");
    require(!relative_context.valid() &&
            relative_context.installation_root.empty(),
        "relative executable path must not be resolved through current working directory");

    const auto project = sentwin::core::ProjectContext::legacy_development(
        root / std::filesystem::path(u8"\u9879\u76ee\u7532"),
        "UnicodeProject", "project-a");
    std::string error;
    require(project.valid(&error), error.c_str());
    require(project.project_file == project.project_root / "SenTwinProject.project",
            "legacy project file must remain project-relative");
    require(project.ensure_writable_directories(&error), error.c_str());
    require(std::filesystem::is_directory(project.artifact_root()),
            "artifact directory must be created");
    require(project.editor_session_path().parent_path() == project.library_root,
            "session must belong to project library");
    require(project.library_root == project.project_root / "Library" &&
            project.temp_root == project.project_root / "Temp",
        "script output and intermediates must remain project scoped");

    auto invalid = project;
    invalid.logs_root = root / "outside";
    require(!invalid.valid(), "path outside project root must be rejected");

    auto blocked = sentwin::core::ProjectContext::legacy_development(
        root / "Blocked", "Blocked", "blocked");
    std::filesystem::create_directories(blocked.project_root);
    std::ofstream(blocked.library_root) << "not a directory";
    require(!blocked.ensure_writable_directories(),
            "a file blocking a required directory must fail");

    std::filesystem::remove_all(root);
    std::cout << "Runtime context tests passed\n";
    return 0;
}
