#include "../../src/core/EditorRuntimeContext.h"
#include "../../src/core/EditorUserDataContext.h"
#include "../../src/core/HubUserDataContext.h"
#include "../../src/core/ProjectCreationService.h"
#include "../../src/hub/EditorInstallationRegistry.h"
#include "../../src/hub/EditorInstallationScanner.h"
#include "../../src/hub/EditorLaunchService.h"
#include "../../src/hub/HubRuntimeContext.h"

#include <cassert>
#include <filesystem>
#include <fstream>

namespace {
using namespace sentwin;
void touch(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).put('\0');
}
bool within(const std::filesystem::path& root, const std::filesystem::path& path) {
    const auto relative = path.lexically_normal().lexically_relative(root.lexically_normal());
    return !relative.empty() && *relative.begin() != "..";
}
void make_editor(const std::filesystem::path& root) {
    touch(root / "SenTwinEditor.exe");
    touch(root / ".sentwin-editor-complete");
    touch(root / "assets/editor/fonts/Inter-Regular.otf");
    touch(root / "assets/editor/icons/sentwin.ico");
    touch(root / "shaders/mesh.vert.spv");
    touch(root / "shaders/mesh.frag.spv");
    touch(root / "shaders/hiz_build.comp.spv");
    touch(root / "shaders/occlusion_cull.comp.spv");
    touch(root / "Runtime/dotnet/host/fxr/10.0.9/hostfxr.dll");
    touch(root / "Managed/SenTwin.ScriptHost.dll");
    touch(root / "Managed/SenTwin.ScriptHost.runtimeconfig.json");
    touch(root / "Tools/SenTwin.ScriptCompiler/SenTwin.ScriptCompiler.exe");
    std::filesystem::create_directories(root / "Templates/Empty/Assets/Scripts");
    touch(root / "Templates/Empty/Assets/Scripts/.gitkeep");
    std::filesystem::create_directories(root / "Templates/Empty/ProjectSettings");
    std::ofstream(root / "Templates/Empty/Template.json", std::ios::binary) <<
        R"({"TemplateId":"Empty","DisplayName":"Empty","Description":"Empty Project","FormatVersion":1})";
    std::ofstream(root / "EditorManifest.json", std::ios::binary) <<
        R"({"FormatVersion":1,"EditorId":"formal-editor-010","EditorVersion":"0.1.0","Platform":"windows","Architecture":"x64","Executable":"SenTwinEditor.exe","BuildType":"Release","BuildCommit":"test","MinimumHubVersion":"0.1.0","DotNetRuntimeVersion":"10.0.9","ScriptApiVersion":"1.0.0","RequiredDirectories":["assets/editor","shaders","Templates","Runtime/dotnet","Managed","Tools/SenTwin.ScriptCompiler"],"IntegrityMarker":".sentwin-editor-complete"})";
}
}

int main() {
    using namespace sentwin;
    const auto original_cwd = std::filesystem::current_path();
    const auto root = std::filesystem::temp_directory_path() /
        L"SenTwin 正式安装 空格 中文 E2E";
    std::filesystem::remove_all(root);
    const auto product = root / L"程序 安装";
    const auto hub_root = product / "Hub";
    const auto editor_root = product / "Editors/0.1.0";
    const auto unrelated = root / L"完全无关 工作目录";
    touch(hub_root / "SenTwinHub.exe");
    touch(hub_root / "Resources/fonts/Inter-Regular.otf");
    touch(hub_root / "Resources/icons/sentwin.ico");
    make_editor(editor_root);
    std::filesystem::create_directories(unrelated);

    const auto hub_user = core::HubUserDataContext::from_windows_local_app_data(
        root / L"用户数据 Hub");
    const auto editor_user = core::EditorUserDataContext::from_windows_local_app_data(
        root / L"用户数据 Editor");
    std::string error;
    assert(hub_user.ensure_writable_directories(&error));
    assert(editor_user.ensure_writable_directories(&error));
    std::filesystem::current_path(unrelated);

    const auto hub = hub::HubRuntimeContext::discover(
        hub_root / "SenTwinHub.exe", hub_user);
    assert(hub.valid(&error));
    assert(!hub.development_compatibility && !hub.development_editor_candidate);
    assert(hub.hub_resources_root == hub_root / "Resources");
    assert(hub.editors_root == product / "Editors");
    assert(hub.editor_installation_registry_file == hub_user.installed_editors_file);

    hub::EditorInstallationRegistry registry(hub.editor_installation_registry_file);
    const auto scan = hub::EditorInstallationScanner::scan(hub.editors_root,
        hub::EditorPlatform::Windows, hub::EditorArchitecture::X64);
    assert(scan.candidates.size() == 1 && scan.candidates.front().valid());
    assert(hub::reconcile_editor_installations(registry, scan).added == 1);
    assert(registry.save(&error));
    const auto* installed = registry.find_by_version("0.1.0");
    assert(installed && installed->installation_root == editor_root);

    const auto editor = core::EditorRuntimeContext::discover(
        installed->editor_executable);
    assert(editor.valid(&error) && editor.required_resources_available(&error));
    assert(editor.installation_root == editor_root);
    assert(editor.template_root == editor_root / "Templates");
    assert(editor.dotnet_root == editor_root / "Runtime/dotnet");
    assert(editor.hostfxr_path ==
        editor_root / "Runtime/dotnet/host/fxr/10.0.9/hostfxr.dll");
    assert(editor.managed_assemblies_root == editor_root / "Managed");
    assert(editor.script_host_assembly ==
        editor_root / "Managed/SenTwin.ScriptHost.dll");
    assert(editor.script_host_runtime_config ==
        editor_root / "Managed/SenTwin.ScriptHost.runtimeconfig.json");
    assert(editor.script_compiler_executable == editor_root /
        "Tools/SenTwin.ScriptCompiler/SenTwin.ScriptCompiler.exe");

    core::ProjectCreationRequest request_a;
    request_a.parent_directory = root / L"用户项目 空格";
    request_a.project_name = "ProjectA";
    request_a.editor_version = "0.1.0";
    std::filesystem::create_directories(request_a.parent_directory);
    const auto project_a = core::ProjectCreationService::create(request_a, editor);
    auto request_b = request_a;
    request_b.project_name = "中文项目B";
    const auto project_b = core::ProjectCreationService::create(request_b, editor);
    assert(project_a.success && project_b.success);
    assert(project_a.context.project_root != project_b.context.project_root);
    assert(project_a.context.assets_root != project_b.context.assets_root);
    assert(project_a.context.library_root != project_b.context.library_root);
    assert(project_a.context.logs_root != project_b.context.logs_root);
    assert(project_a.context.temp_root != project_b.context.temp_root);
    assert(project_a.context.project_settings_root != project_b.context.project_settings_root);

    auto context_a = project_a.context;
    auto context_b = project_b.context;
    context_a.editor_session_file = editor_user.project_session_file(context_a.project_uuid);
    context_b.editor_session_file = editor_user.project_session_file(context_b.project_uuid);
    touch(context_a.editor_session_file);
    touch(context_b.editor_session_file);
    touch(context_a.assets_root / "only-a.asset");
    touch(context_b.assets_root / "only-b.asset");
    assert(!std::filesystem::exists(context_a.assets_root / "only-b.asset"));
    assert(!std::filesystem::exists(context_b.assets_root / "only-a.asset"));
    assert(context_a.editor_session_file != context_b.editor_session_file);

    std::filesystem::path launched_executable;
    std::vector<std::string> launched_arguments;
    hub::EditorLaunchService launcher([&](const auto& executable, const auto& arguments) {
        launched_executable = executable;
        launched_arguments = arguments;
        return hub::EditorLaunchResult{.editor_executable=executable,
            .arguments=arguments, .process_id=1234, .success=true};
    }, [](uint64_t) { return false; });
    assert(launcher.launch(context_b, *installed).success);
    assert(launched_executable == editor_root / "SenTwinEditor.exe");
    assert(launched_arguments.size() == 2 && launched_arguments[0] == "--project");
    assert(std::filesystem::u8path(launched_arguments[1]) == context_b.project_file);

    // Every write belongs to exactly one user-data or project root; none lands
    // in Hub/Editor installation or the unrelated Current Working Directory.
    assert(within(hub_user.root, hub.hub_settings_file));
    assert(within(hub_user.root, hub.editor_installation_registry_file));
    assert(within(editor_user.user_settings_root, context_a.editor_session_file));
    assert(within(editor_user.user_settings_root, context_b.editor_session_file));
    assert(!std::filesystem::exists(hub_root / "Library"));
    assert(!std::filesystem::exists(editor_root / "Library"));
    assert(std::filesystem::is_empty(unrelated));
    assert(root.string().find("E:/Dev/SenTwin") == std::string::npos);

    std::filesystem::current_path(original_cwd);
    std::filesystem::remove_all(root);
}
