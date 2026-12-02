#include "../../src/editor/EditorProjectLifecycle.h"
#include "../../src/core/ProjectDescriptor.h"

#include <cassert>
#include <filesystem>
#include <iostream>
#include <memory>

namespace {

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

std::filesystem::path create_project(
    const std::filesystem::path& root,
    std::string uuid = "12345678-1234-4234-8234-123456789abc") {
    std::filesystem::create_directories(root);
    sentwin::core::ProjectDescriptor descriptor;
    descriptor.engine_version = "0.1.0";
    descriptor.project_name = "Lifecycle";
    descriptor.project_uuid = std::move(uuid);
    const auto file = root / "Lifecycle.project";
    std::string error;
    require(sentwin::core::ProjectDescriptorSerializer::save(
        file, descriptor, &error), error.c_str());
    return file;
}

class FakeScriptServices final
    : public sentwin::editor::IEditorProjectScriptServices {
public:
    explicit FakeScriptServices(
        std::string uuid,
        std::shared_ptr<std::vector<std::string>> shared_events = {})
        : uuid_(std::move(uuid)), shared_events_(std::move(shared_events)) {}
    const std::string& project_uuid() const noexcept override { return uuid_; }
    void begin_close() noexcept override {
        if (began_close) return;
        began_close = true;
        ++begin_close_calls;
        events.push_back("cancel-compilation");
        if (shared_events_) shared_events_->push_back("cancel-compilation");
    }
    sentwin::editor::EditorProjectScriptCloseResult close(
        std::chrono::milliseconds) noexcept override {
        ++close_calls;
        events.push_back("release-runtime");
        if (shared_events_) shared_events_->push_back("release-runtime");
        return timeout
            ? sentwin::editor::EditorProjectScriptCloseResult{
                  false, true, "managed call timeout"}
            : sentwin::editor::EditorProjectScriptCloseResult{};
    }
    sentwin::editor::ScriptCompilationService*
        compilation_service() noexcept override { return nullptr; }
    sentwin::runtime::IScriptRuntime* script_runtime() noexcept override {
        return nullptr;
    }
    std::uint64_t loaded_generation() const noexcept override { return 7; }
    std::string uuid_;
    int begin_close_calls = 0;
    int close_calls = 0;
    bool timeout = false;
    bool began_close = false;
    std::vector<std::string> events;
    std::shared_ptr<std::vector<std::string>> shared_events_;
};

void initialize_through_artifacts(
    sentwin::editor::EditorProjectLifecycle& lifecycle) {
    using Stage = sentwin::editor::EditorProjectInitializationStage;
    require(lifecycle.mark_initialized(Stage::ProjectLog), "ProjectLog failed");
    require(lifecycle.mark_initialized(Stage::AssetManager), "AssetManager failed");
    require(lifecycle.mark_initialized(Stage::AssetRegistry), "AssetRegistry failed");
    require(lifecycle.mark_initialized(Stage::ArtifactRegistry), "ArtifactRegistry failed");
}

} // namespace

int main() {
    using namespace sentwin::editor;
    const auto root = std::filesystem::temp_directory_path() /
        "SenTwinEditorProjectLifecycleTests";
    std::filesystem::remove_all(root);
    const auto project_file = create_project(root / "Project");

    EditorProjectLifecycle lifecycle;
    const auto loaded = lifecycle.load(project_file);
    require(loaded.success && lifecycle.state() == EditorProjectState::Loading,
        "Valid Project did not enter Loading");
    initialize_through_artifacts(lifecycle);
    auto scripts = std::make_unique<FakeScriptServices>(
        lifecycle.project_context()->project_uuid);
    require(lifecycle.install_script_services(std::move(scripts)),
        "Project Script services were rejected");
    const EditorProjectInitializationStage stages[] = {
        EditorProjectInitializationStage::SceneSession,
        EditorProjectInitializationStage::Renderer,
    };
    for (const auto stage : stages)
        require(lifecycle.mark_initialized(stage),
            "Valid initialization stage was rejected");
    require(lifecycle.state() == EditorProjectState::Loaded,
        "Renderer completion did not enter Loaded");
    const auto loaded_token = lifecycle.operation_token();
    require(lifecycle.begin_close() &&
            lifecycle.state() == EditorProjectState::Closing &&
            lifecycle.cancellation_requested() &&
            lifecycle.project_context().has_value(),
        "Closing must cancel new work while retaining ProjectContext");
    require(lifecycle.operation_token() != loaded_token &&
            lifecycle.cancel_close() &&
            lifecycle.state() == EditorProjectState::Loaded &&
            lifecycle.project_context().has_value(),
        "Cancelling Project close did not restore Loaded state");
    require(lifecycle.begin_close(),
        "Project could not re-enter Closing after cancellation");
    lifecycle.begin_script_close();
    require(lifecycle.release_script_services().success,
        "Project Script services did not close before ProjectContext");
    require(lifecycle.complete_close() &&
            lifecycle.state() == EditorProjectState::Closed &&
            !lifecycle.project_context(),
        "Normal Project close did not release lifecycle context");

    const auto project_a_token = lifecycle.operation_token();
    require(lifecycle.load(project_file).success &&
            lifecycle.operation_token() != project_a_token,
        "Loading a replacement Project did not invalidate Project A tokens");
    initialize_through_artifacts(lifecycle);
    auto replacement = std::make_unique<FakeScriptServices>(
        lifecycle.project_context()->project_uuid);
    require(lifecycle.install_script_services(std::move(replacement)) &&
            lifecycle.begin_close() &&
            lifecycle.release_script_services().success &&
            lifecycle.complete_close(),
        "Replacement Project did not close safely");

    EditorProjectLifecycle cross_project;
    require(cross_project.load(project_file).success,
        "Cross-project fixture did not load");
    initialize_through_artifacts(cross_project);
    std::string error;
    require(!cross_project.install_script_services(
                std::make_unique<FakeScriptServices>("project-b"), &error) &&
            !error.empty(),
        "Project B Script services entered Project A lifecycle");
    require(cross_project.begin_close() && cross_project.complete_close(),
        "Cross-project fixture did not close");

    EditorProjectLifecycle missing;
    const auto missing_result = missing.load(root / "Missing.project");
    require(!missing_result.success &&
            missing_result.error ==
                EditorProjectLifecycleError::ProjectLoadFailed &&
            missing.state() == EditorProjectState::Failed,
        "Missing Project did not enter Failed");

    EditorProjectLifecycle cancelled;
    require(cancelled.load(project_file).success,
        "Cancellation fixture did not start");
    cancelled.request_cancel();
    error.clear();
    require(!cancelled.mark_initialized(
                EditorProjectInitializationStage::ProjectLog, &error) &&
            cancelled.state() == EditorProjectState::Failed &&
            !error.empty(),
        "Initialization cancellation was not observed");
    require(cancelled.begin_close() && cancelled.complete_close(),
        "Cancelled initialization did not close safely");

    EditorProjectLifecycle out_of_order;
    require(out_of_order.load(project_file).success,
        "Ordering fixture did not start");
    require(!out_of_order.mark_initialized(
                EditorProjectInitializationStage::AssetRegistry, &error) &&
            out_of_order.state() == EditorProjectState::Failed,
        "Out-of-order initialization was accepted");
    require(out_of_order.begin_close() && out_of_order.complete_close(),
        "Failed initialization did not close safely");

    EditorProjectLifecycle loading_close;
    require(loading_close.load(project_file).success &&
            loading_close.begin_close() && loading_close.complete_close(),
        "Project could not close safely while still Loading");

    EditorProjectLifecycle play_close;
    require(play_close.load(project_file).success,
        "Play-close fixture did not load");
    initialize_through_artifacts(play_close);
    auto play_events = std::make_shared<std::vector<std::string>>();
    auto play_services = std::make_unique<FakeScriptServices>(
        play_close.project_context()->project_uuid, play_events);
    require(play_close.install_script_services(std::move(play_services)) &&
            play_close.mark_initialized(
                EditorProjectInitializationStage::SceneSession) &&
            play_close.mark_initialized(
                EditorProjectInitializationStage::Renderer) &&
            play_close.begin_close(),
        "Play-close fixture could not begin close");
    play_close.begin_script_close();
    play_events->push_back("stop-play");
    play_events->push_back("on-disable");
    play_events->push_back("on-destroy");
    play_events->push_back("release-instances");
    require(play_close.release_script_services().success &&
            play_close.complete_close() &&
            *play_events == std::vector<std::string>{
                "cancel-compilation", "stop-play", "on-disable",
                "on-destroy", "release-instances", "release-runtime"},
        "Play close did not preserve Script cancellation/lifecycle/release order");

    EditorProjectLifecycle timeout_close;
    require(timeout_close.load(project_file).success,
        "Timeout fixture did not load");
    initialize_through_artifacts(timeout_close);
    auto timeout_services = std::make_unique<FakeScriptServices>(
        timeout_close.project_context()->project_uuid);
    timeout_services->timeout = true;
    require(timeout_close.install_script_services(std::move(timeout_services)) &&
            timeout_close.begin_close(),
        "Timeout fixture could not begin close");
    const auto timed_out = timeout_close.release_script_services(
        std::chrono::milliseconds{1});
    require(!timed_out.success && timed_out.timed_out &&
            !timeout_close.complete_close(&error) &&
            timeout_close.project_context().has_value(),
        "Timeout violently released Script services or ProjectContext");

    for (int cycle = 0; cycle < 4; ++cycle) {
        EditorProjectLifecycle repeated;
        require(repeated.load(project_file).success,
            "Repeated Project open failed");
        initialize_through_artifacts(repeated);
        auto service = std::make_unique<FakeScriptServices>(
            repeated.project_context()->project_uuid);
        require(repeated.install_script_services(std::move(service)) &&
                repeated.mark_initialized(
                    EditorProjectInitializationStage::SceneSession) &&
                repeated.mark_initialized(
                    EditorProjectInitializationStage::Renderer) &&
                repeated.begin_close() &&
                repeated.release_script_services().success &&
                repeated.complete_close(),
            "Continuous Project open/close leaked lifecycle state");
    }

    std::filesystem::remove_all(root);
    std::cout << "EditorProjectLifecycle tests passed\n";
    return 0;
}
