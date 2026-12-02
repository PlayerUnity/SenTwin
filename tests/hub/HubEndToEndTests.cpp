#include "../../src/core/EngineVersionCompatibility.h"
#include "../../src/core/ProjectCreationService.h"
#include "../../src/core/ProjectDescriptor.h"
#include "../../src/core/ProjectLoader.h"
#include "../../src/hub/EditorLaunchService.h"
#include "../../src/hub/HubProjectController.h"
#include "../../src/hub/HubTaskQueue.h"
#include "../../src/hub/OpenExistingProjectJob.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {

using namespace std::chrono_literals;

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

void touch(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).put('\0');
}

sentwin::core::EditorRuntimeContext make_editor_context(
    const std::filesystem::path& root) {
    sentwin::core::EditorRuntimeContext context;
    context.installation_root = root / "Editor Installation";
    context.editor_resources_root = context.installation_root / "assets/editor";
    context.shader_root = context.installation_root / "shaders";
    context.font_root = context.editor_resources_root / "fonts";
    context.icon_root = context.editor_resources_root / "icons";
    context.theme_resource_root = context.editor_resources_root / "themes";
    context.builtin_resource_root = context.editor_resources_root / "builtin";
    context.template_root = context.installation_root / "Templates";
    std::filesystem::create_directories(context.template_root / "Empty/Assets");
    std::filesystem::create_directories(
        context.template_root / "Empty/ProjectSettings");
    std::ofstream(context.template_root / "Empty/Template.json") <<
        R"({"TemplateId":"Empty","DisplayName":"Empty","Description":"Empty Project","FormatVersion":1})";
    return context;
}

sentwin::hub::OpenExistingProjectResult wait_for_open(
    sentwin::hub::OpenExistingProjectJob& job) {
    for (int attempt = 0; attempt < 500; ++attempt) {
        if (auto result = job.take_ready_result()) return *result;
        std::this_thread::sleep_for(2ms);
    }
    throw std::runtime_error("Open Existing Project job timed out");
}

sentwin::hub::HubProjectRelocationResult wait_for_relocation(
    sentwin::hub::HubProjectController& controller) {
    for (int attempt = 0; attempt < 500; ++attempt) {
        controller.poll_validation_results();
        if (auto result = controller.take_relocation_result()) return *result;
        std::this_thread::sleep_for(2ms);
    }
    throw std::runtime_error("Locate Project job timed out");
}

} // namespace

int main() {
    using namespace sentwin;
    const auto root = (std::filesystem::temp_directory_path() /
        L"SenTwin Hub End To End 涓枃 Tests").lexically_normal();
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);

    // Every persistent path in this test is explicitly rooted here. In
    // particular, no EditorUserDataContext discovery or real recent-projects
    // file is used.
    const auto recent_file = root / "Isolated User Data/RecentProjects.json";
    const auto editor_context = make_editor_context(root);
    const auto installation_sentinel =
        editor_context.installation_root / "installation-sentinel.txt";
    const auto user_data_sentinel =
        recent_file.parent_path() / "user-data-sentinel.txt";
    touch(installation_sentinel);
    touch(user_data_sentinel);

    hub::HubProjectController controller;
    const auto initial = controller.load(recent_file);
    require(!initial.damaged && controller.projects().empty(),
        "First Hub launch did not produce an empty project list");
    require(!std::filesystem::exists(recent_file),
        "First Hub launch unexpectedly persisted a real project list");

    core::ProjectCreationRequest request;
    request.parent_directory = root / "Projects With Spaces";
    request.project_name = "忙聲掳氓颅聴氓颅陋莽聰聼茅隆鹿莽聸庐";
    std::filesystem::create_directories(request.parent_directory);
    const auto created = core::ProjectCreationService::create(
        request, editor_context);
    require(created.success &&
            std::filesystem::is_regular_file(created.context.project_file),
        "Chinese project creation failed");
    std::string error;
    require(controller.add_project(
            core::ProjectLoader::load(created.context.project_file), &error),
        "Created project was not added to Recent Projects");

    hub::HubProjectController restored_controller;
    const auto restored = restored_controller.load(recent_file);
    require(!restored.damaged && restored_controller.projects().size() == 1 &&
            restored_controller.projects().front().project_name ==
                request.project_name,
        "Recent project was not displayed after Hub restart");

    hub::OpenExistingProjectJob open_job;
    require(open_job.start(created.context.project_file),
        "Open Existing Project job did not start");
    const auto opened = wait_for_open(open_job);
    require(opened.state == hub::OpenExistingProjectState::Completed &&
            opened.load_result.success,
        "Existing project did not open successfully");

    const auto original_root = created.context.project_root;
    const auto relocated_root = root / "Relocated Projects" /
        original_root.filename();
    std::filesystem::create_directories(relocated_root.parent_path());
    std::filesystem::rename(original_root, relocated_root);
    require(restored_controller.refresh(&error),
        "Recent Projects refresh failed after project move");
    require(!restored_controller.projects().front().path_available,
        "Missing recent-project path was not detected");
    const auto relocated_file = relocated_root /
        created.context.project_file.filename();
    require(restored_controller.request_relocation(
            created.context.project_uuid, relocated_file, &error),
        "Locate Project did not start");
    const auto relocated = wait_for_relocation(restored_controller);
    require(relocated.status == hub::HubProjectRelocationStatus::Relocated,
        "Locate Project rejected a matching UUID");

    core::ProjectCreationRequest other_request;
    other_request.parent_directory = root / "Other Projects";
    other_request.project_name = "OtherProject";
    std::filesystem::create_directories(other_request.parent_directory);
    const auto other = core::ProjectCreationService::create(
        other_request, editor_context);
    require(other.success, "Second project creation failed");
    require(created.context.project_root != other.context.project_root &&
            created.context.assets_root != other.context.assets_root &&
            created.context.library_root != other.context.library_root &&
            created.context.logs_root != other.context.logs_root &&
            created.context.temp_root != other.context.temp_root &&
            created.context.project_settings_root !=
                other.context.project_settings_root,
        "Two Hub-created projects do not have isolated runtime roots");
    touch(relocated_root / "Assets/project-one.asset");
    touch(other.context.assets_root / "project-two.asset");
    touch(relocated_root / "Library/project-one.cache");
    touch(other.context.library_root / "project-two.cache");
    touch(relocated_root / "Logs/project-one.log");
    touch(other.context.logs_root / "project-two.log");
    touch(relocated_root / "Temp/project-one.tmp");
    touch(other.context.temp_root / "project-two.tmp");
    touch(relocated_root / "ProjectSettings/project-one.json");
    touch(other.context.project_settings_root / "project-two.json");
    require(!std::filesystem::exists(
                relocated_root / "Assets/project-two.asset") &&
            !std::filesystem::exists(
                other.context.assets_root / "project-one.asset") &&
            !std::filesystem::exists(
                relocated_root / "Library/project-two.cache") &&
            !std::filesystem::exists(
                other.context.library_root / "project-one.cache") &&
            !std::filesystem::exists(
                relocated_root / "Logs/project-two.log") &&
            !std::filesystem::exists(
                other.context.logs_root / "project-one.log") &&
            !std::filesystem::exists(
                relocated_root / "Temp/project-two.tmp") &&
            !std::filesystem::exists(
                other.context.temp_root / "project-one.tmp") &&
            !std::filesystem::exists(
                relocated_root / "ProjectSettings/project-two.json") &&
            !std::filesystem::exists(
                other.context.project_settings_root / "project-one.json"),
        "Project Assets, Library, Logs, Temp or settings leaked across roots");
    require(restored_controller.request_relocation(
            created.context.project_uuid, other.context.project_file, &error),
        "Mismatched Locate Project did not start");
    const auto mismatch = wait_for_relocation(restored_controller);
    require(mismatch.status == hub::HubProjectRelocationStatus::UuidMismatch &&
            mismatch.candidate.context.project_uuid == other.context.project_uuid,
        "Locate Project did not distinguish a different project UUID");

    const auto damaged_file = root / "Damaged/Damaged.project";
    std::filesystem::create_directories(damaged_file.parent_path());
    std::ofstream(damaged_file, std::ios::binary) << "{ damaged";
    hub::OpenExistingProjectJob damaged_job;
    require(damaged_job.start(damaged_file), "Damaged project job did not start");
    const auto damaged = wait_for_open(damaged_job);
    require(!damaged.load_result.success && damaged.load_result.error ==
            core::ProjectLoadError::ProjectFileInvalid,
        "Damaged .project was not rejected");

    auto incompatible_descriptor = other.descriptor;
    incompatible_descriptor.project_name = "Incompatible";
    incompatible_descriptor.project_uuid =
        "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa";
    incompatible_descriptor.engine_version = "9.0.0";
    const auto incompatible_file = root / "Incompatible/Incompatible.project";
    std::filesystem::create_directories(incompatible_file.parent_path());
    require(core::ProjectDescriptorSerializer::save(
            incompatible_file, incompatible_descriptor, &error),
        "Could not write incompatible project fixture");
    const auto incompatible = core::ProjectLoader::validate_read_only(
        incompatible_file);
    require(!incompatible.success && incompatible.error ==
            core::ProjectLoadError::EngineVersionMismatch,
        "Incompatible project version was not rejected");

    hub::EditorInstallation runtime;
    runtime.editor_id.value = "editor-current";
    runtime.editor_version = std::string(core::current_editor_version());
    runtime.editor_executable = root / "Missing Editor/SenTwinEditor.exe";
    runtime.installation_root = runtime.editor_executable.parent_path();
    hub::EditorLaunchService missing_editor_service;
    require(missing_editor_service.launch(relocated.candidate.context, runtime).error ==
            hub::EditorLaunchError::InvalidEditorExecutable,
        "Missing SenTwinEditor executable was not reported");

    runtime.editor_executable =
        root / "Editor Installation With Spaces/SenTwinEditor.exe";
    runtime.installation_root = runtime.editor_executable.parent_path();
    touch(runtime.editor_executable);
    std::filesystem::path launched_executable;
    std::vector<std::string> launched_arguments;
    uint64_t next_pid = 700;
    hub::EditorLaunchService launch_service(
        [&](const std::filesystem::path& executable,
            const std::vector<std::string>& arguments) {
            launched_executable = executable;
            launched_arguments = arguments;
            hub::EditorLaunchResult result;
            result.success = true;
            result.editor_executable = executable;
            result.arguments = arguments;
            result.process_id = next_pid++;
            return result;
        }, [](uint64_t) { return true; });
    const auto launched = launch_service.launch(relocated.candidate.context,
        runtime);
    require(launched.success && launched_executable ==
            runtime.editor_executable && launched_arguments.size() == 2 &&
            launched_arguments[0] == "--project" &&
            std::filesystem::u8path(launched_arguments[1]) == relocated_file,
        "Editor launch did not preserve a project path containing spaces");
    const auto duplicate = launch_service.launch(relocated.candidate.context,
        runtime);
    require(!duplicate.success && duplicate.error ==
            hub::EditorLaunchError::AlreadyRunning,
        "Duplicate launch of the same project was not intercepted");

    std::atomic<bool> worker_started{false};
    hub::HubTaskQueue queue;
    queue.submit(hub::HubTaskType::ProjectValidation, "Long validation", true,
        [&](hub::HubTaskContext& context) {
            worker_started = true;
            while (!context.cancellation_requested())
                std::this_thread::sleep_for(1ms);
            return hub::HubTaskExecutionResult{false, "cancelled by shutdown"};
        });
    for (int attempt = 0; attempt < 200 && !worker_started; ++attempt)
        std::this_thread::sleep_for(1ms);
    require(worker_started, "Shutdown cancellation task did not start");
    queue.shutdown();
    const auto tasks = queue.snapshot();
    require(queue.active_count() == 0 && tasks.size() == 1 &&
            tasks.front().state == hub::HubTaskState::Cancelled,
        "Hub shutdown did not cancel its outstanding task");

    require(recent_file.string().find(root.string()) == 0,
        "End-to-end test escaped its isolated RecentProjectsStore");
    require(std::filesystem::is_regular_file(installation_sentinel) &&
            std::filesystem::is_regular_file(user_data_sentinel) &&
            !std::filesystem::exists(
                editor_context.installation_root / "Library") &&
            !std::filesystem::exists(
                editor_context.installation_root / "Logs") &&
            !std::filesystem::exists(
                recent_file.parent_path() / "Assets") &&
            !std::filesystem::exists(
                recent_file.parent_path() / "Library"),
        "Editor Installation or Editor User Data was used as a User Project");
    std::filesystem::remove_all(root);
    std::cout << "SenTwin Hub end-to-end tests passed\n";
    return 0;
}
