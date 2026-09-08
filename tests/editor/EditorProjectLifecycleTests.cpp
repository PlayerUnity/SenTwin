#include "../../src/editor/EditorProjectLifecycle.h"
#include "../../src/core/ProjectDescriptor.h"

#include <cassert>
#include <filesystem>
#include <iostream>

namespace {

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

std::filesystem::path create_project(
    const std::filesystem::path& root) {
    std::filesystem::create_directories(root);
    nexus::core::ProjectDescriptor descriptor;
    descriptor.engine_version = "0.1.0";
    descriptor.project_name = "Lifecycle";
    descriptor.project_uuid = "12345678-1234-4234-8234-123456789abc";
    const auto file = root / "Lifecycle.nproject";
    std::string error;
    require(nexus::core::ProjectDescriptorSerializer::save(
        file, descriptor, &error), error.c_str());
    return file;
}

} // namespace

int main() {
    using namespace nexus::editor;
    const auto root = std::filesystem::temp_directory_path() /
        "NexusEditorProjectLifecycleTests";
    std::filesystem::remove_all(root);
    const auto project_file = create_project(root / "Project");

    EditorProjectLifecycle lifecycle;
    const auto loaded = lifecycle.load(project_file);
    require(loaded.success && lifecycle.state() == EditorProjectState::Loading,
        "Valid Project did not enter Loading");
    const EditorProjectInitializationStage stages[] = {
        EditorProjectInitializationStage::ProjectLog,
        EditorProjectInitializationStage::AssetManager,
        EditorProjectInitializationStage::AssetRegistry,
        EditorProjectInitializationStage::ArtifactRegistry,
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
    require(lifecycle.complete_close() &&
            lifecycle.state() == EditorProjectState::Closed &&
            !lifecycle.project_context(),
        "Normal Project close did not release lifecycle context");

    const auto project_a_token = lifecycle.operation_token();
    require(lifecycle.load(project_file).success &&
            lifecycle.operation_token() != project_a_token,
        "Loading a replacement Project did not invalidate Project A tokens");
    require(lifecycle.begin_close() && lifecycle.complete_close(),
        "Replacement Project did not close safely");

    EditorProjectLifecycle missing;
    const auto missing_result = missing.load(root / "Missing.nproject");
    require(!missing_result.success &&
            missing_result.error ==
                EditorProjectLifecycleError::ProjectLoadFailed &&
            missing.state() == EditorProjectState::Failed,
        "Missing Project did not enter Failed");

    EditorProjectLifecycle cancelled;
    require(cancelled.load(project_file).success,
        "Cancellation fixture did not start");
    cancelled.request_cancel();
    std::string error;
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

    std::filesystem::remove_all(root);
    std::cout << "EditorProjectLifecycle tests passed\n";
    return 0;
}
