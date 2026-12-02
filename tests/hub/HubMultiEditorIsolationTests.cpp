#include "../../src/core/EditorUserDataContext.h"
#include "../../src/core/ProjectDescriptor.h"
#include "../../src/core/ProjectLoader.h"
#include "../../src/hub/EditorInstallationRegistry.h"
#include "../../src/hub/EditorInstallationScanner.h"
#include "../../src/hub/EditorLaunchService.h"
#include "../../src/hub/EditorUninstallService.h"
#include "../../src/hub/EditorVersionResolver.h"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <set>

namespace {
using namespace sentwin;

void touch(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).put('\0');
}

void make_editor(const std::filesystem::path& root,
    std::string_view id, std::string_view version) {
    std::filesystem::create_directories(root / "assets/editor");
    std::filesystem::create_directories(root / "shaders");
    std::filesystem::create_directories(root / "Templates");
    touch(root / "SenTwinEditor.exe");
    touch(root / ".sentwin-editor-complete");
    std::ofstream(root / "EditorManifest.json", std::ios::binary) <<
        "{\"FormatVersion\":1,\"EditorId\":\"" << id <<
        "\",\"EditorVersion\":\"" << version <<
        "\",\"Platform\":\"windows\",\"Architecture\":\"x64\"," 
        "\"Executable\":\"SenTwinEditor.exe\",\"BuildType\":\"Release\","
        "\"BuildCommit\":\"test\",\"MinimumHubVersion\":\"0.1.0\"," 
        "\"DotNetRuntimeVersion\":\"10.0.9\",\"ScriptApiVersion\":\"1.0.0\","
        "\"RequiredDirectories\":[\"assets/editor\",\"shaders\",\"Templates\"],"
        "\"IntegrityMarker\":\".sentwin-editor-complete\"}";
}

core::ProjectLoadResult make_project(const std::filesystem::path& root,
    std::string_view name, std::string_view uuid, std::string_view version) {
    std::filesystem::create_directories(root);
    core::ProjectDescriptor descriptor;
    descriptor.project_name = std::string(name);
    descriptor.project_uuid = std::string(uuid);
    descriptor.engine_version = std::string(version);
    const auto file = root / (std::string(name) + ".project");
    std::string error;
    assert(core::ProjectDescriptorSerializer::save(file, descriptor, &error));
    auto result = core::ProjectLoader::load(file);
    if (!result.success && result.error == core::ProjectLoadError::EngineVersionMismatch) {
        result.descriptor = descriptor;
        result.context.project_file = std::filesystem::absolute(file).lexically_normal();
        result.context.project_root = result.context.project_file.parent_path();
        result.context.assets_root = result.context.project_root / descriptor.assets_directory;
        result.context.library_root = result.context.project_root / descriptor.library_directory;
        result.context.logs_root = result.context.project_root / descriptor.logs_directory;
        result.context.temp_root = result.context.project_root / descriptor.temp_directory;
        result.context.project_settings_root = result.context.project_root /
            descriptor.project_settings_directory;
        result.context.project_name = descriptor.project_name;
        result.context.project_uuid = descriptor.project_uuid;
        assert(result.context.ensure_writable_directories(&error));
        result.error = core::ProjectLoadError::None;
        result.success = true;
    }
    return result;
}
}

int main() {
    using namespace sentwin;
    const auto root = std::filesystem::temp_directory_path() /
        L"SenTwin Multi Editor 两项目隔离 Tests";
    std::filesystem::remove_all(root);
    const auto editors = root / "Hub/Editors";
    make_editor(editors / "0.1.0", "editor-010", "0.1.0");
    make_editor(editors / "0.2.0", "editor-020", "0.2.0");

    hub::EditorInstallationRegistry registry(root / "Hub/InstalledEditors.json");
    const auto scan = hub::EditorInstallationScanner::scan(editors,
        hub::EditorPlatform::Windows, hub::EditorArchitecture::X64);
    assert(scan.candidates.size() == 2);
    const auto reconcile = hub::reconcile_editor_installations(registry, scan);
    assert(reconcile.added == 2 && registry.list().size() == 2);
    assert(registry.save());

    auto project_a = make_project(root / "Projects/ProjectA", "ProjectA",
        "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa", "0.1.0");
    auto project_b = make_project(root / "Projects/ProjectB", "ProjectB",
        "bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb", "0.2.0");
    assert(project_a.success && project_b.success);

    const auto editor_a = hub::EditorVersionResolver::resolve(
        project_a.descriptor, registry);
    const auto editor_b = hub::EditorVersionResolver::resolve(
        project_b.descriptor, registry);
    assert(editor_a.resolution == hub::EditorVersionResolution::ExactMatch &&
        editor_a.selected->editor_version == "0.1.0");
    assert(editor_b.resolution == hub::EditorVersionResolution::ExactMatch &&
        editor_b.selected->editor_version == "0.2.0");

    const auto user_data = core::EditorUserDataContext::from_windows_local_app_data(
        root / "Local App Data");
    project_a.context.editor_session_file = user_data.project_session_file(
        project_a.context.project_uuid);
    project_b.context.editor_session_file = user_data.project_session_file(
        project_b.context.project_uuid);
    touch(project_a.context.assets_root / "a.asset");
    touch(project_a.context.library_root / "a.cache");
    touch(project_a.context.logs_root / "a.log");
    touch(project_a.context.temp_root / "a.tmp");
    touch(project_a.context.project_settings_root / "a.json");
    touch(project_a.context.editor_session_file);
    touch(project_b.context.assets_root / "b.asset");
    touch(project_b.context.library_root / "b.cache");
    touch(project_b.context.logs_root / "b.log");
    touch(project_b.context.temp_root / "b.tmp");
    touch(project_b.context.project_settings_root / "b.json");
    touch(project_b.context.editor_session_file);
    assert(project_a.context.project_root != project_b.context.project_root);
    assert(project_a.context.assets_root != project_b.context.assets_root);
    assert(project_a.context.library_root != project_b.context.library_root);
    assert(project_a.context.logs_root != project_b.context.logs_root);
    assert(project_a.context.temp_root != project_b.context.temp_root);
    assert(project_a.context.project_settings_root != project_b.context.project_settings_root);
    assert(project_a.context.editor_session_file != project_b.context.editor_session_file);
    assert(!std::filesystem::exists(project_a.context.assets_root / "b.asset"));
    assert(!std::filesystem::exists(project_b.context.assets_root / "a.asset"));

    assert(registry.set_default("editor-020"));
    assert(registry.default_installation()->editor_version == "0.2.0");
    // Existing projects remain resolved from their descriptor, not the default.
    assert(hub::EditorVersionResolver::resolve(project_a.descriptor, registry)
        .selected->editor_version == "0.1.0");
    core::ProjectDescriptor new_project;
    new_project.engine_version = registry.default_installation()->editor_version;
    assert(new_project.engine_version == "0.2.0");

    uint64_t next_pid = 100;
    std::set<uint64_t> running;
    hub::EditorLaunchService launch_service(
        [&](const auto& executable, const auto& arguments) {
            hub::EditorLaunchResult result;
            result.success = true;
            result.editor_executable = executable;
            result.arguments = arguments;
            result.process_id = next_pid++;
            running.insert(result.process_id);
            return result;
        }, [&](uint64_t pid) { return running.contains(pid); });
    assert(launch_service.launch(project_a.context, *editor_a.selected).success);
    assert(launch_service.launch(project_b.context, *editor_b.selected).success);
    assert(launch_service.processes().size() == 2);
    // Destroying/closing Hub services does not terminate Editor processes.
    { hub::EditorLaunchService hub_lifetime_service = std::move(launch_service); }
    assert(running.size() == 2);
    // Re-create tracking service to verify process state refresh deterministically.
    hub::EditorLaunchService state_service(
        [&](const auto& executable, const auto& arguments) {
            hub::EditorLaunchResult result{.editor_executable=executable,
                .arguments=arguments, .process_id=next_pid++, .success=true};
            running.insert(result.process_id); return result;
        }, [&](uint64_t pid) { return running.contains(pid); });
    const auto tracked = state_service.launch(project_a.context, *editor_a.selected);
    running.erase(tracked.process_id);
    state_service.refresh_process_states();
    assert(state_service.processes().front().state == hub::EditorProcessState::Exited);

    auto uninstall_a = *registry.find_by_version("0.1.0");
    assert(hub::EditorUninstallService::uninstall_validated(
        uninstall_a, editors).success);
    registry.remove_record(uninstall_a.editor_id.value);
    assert(hub::EditorVersionResolver::resolve(project_a.descriptor, registry)
        .resolution != hub::EditorVersionResolution::ExactMatch);
    assert(hub::EditorVersionResolver::resolve(project_b.descriptor, registry)
        .resolution == hub::EditorVersionResolution::ExactMatch);

    std::filesystem::remove_all(root);
}
