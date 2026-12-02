#include "../../src/hub/ProjectCreationJob.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
}

int main() {
    const auto root = std::filesystem::temp_directory_path() /
        "SenTwinHubProjectCreationJobTests";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(
        root / "Editor/Templates/Empty/ProjectSettings");
    std::ofstream(root / "Editor/Templates/Empty/ProjectSettings/Defaults.json")
        << "{\"format_version\":1}";

    sentwin::core::EditorRuntimeContext editor;
    editor.template_root = root / "Editor/Templates";
    sentwin::core::ProjectCreationRequest request;
    request.parent_directory = root;
    request.project_name = "AsyncFactory";

    sentwin::hub::ProjectCreationJob job;
    require(job.start(request, editor), "Creation Job did not start");
    require(!job.start(request, editor),
        "Creation Job allowed a concurrent second task");
    require(job.ticket() != nullptr, "Creation Job did not expose a ticket");

    std::optional<sentwin::hub::HubProjectCreationResult> result;
    for (int attempt = 0; attempt < 500 && !result; ++attempt) {
        result = job.take_ready_result();
        if (!result) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    require(result.has_value(), "Creation Job did not complete");
    require(result->state == sentwin::hub::HubProjectCreationState::Completed &&
            result->creation.success,
        "Creation Job did not return a successful result");
    require(std::filesystem::is_regular_file(
            root / "AsyncFactory/AsyncFactory.project"),
        "Creation Job did not publish the Project");
    for (const auto& entry : std::filesystem::directory_iterator(root))
        require(entry.path().filename().string().find(".sentwin-create-") ==
                std::string::npos,
            "Creation Job left a transaction directory");

    sentwin::hub::ProjectCreationJob failed_job;
    sentwin::core::EditorRuntimeContext missing_template_editor;
    missing_template_editor.template_root = root / "MissingTemplates";
    request.project_name = "MustNotRemain";
    require(failed_job.start(request, missing_template_editor),
        "Failing Creation Job did not start");
    result.reset();
    for (int attempt = 0; attempt < 500 && !result; ++attempt) {
        result = failed_job.take_ready_result();
        if (!result) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    require(result && result->state ==
            sentwin::hub::HubProjectCreationState::Failed,
        "Template failure was not reported by Creation Job");
    require(result->creation.stage ==
            sentwin::core::ProjectCreationStage::CopyTemplate,
        "Creation Job did not preserve the failure stage");
    require(!std::filesystem::exists(root / "MustNotRemain"),
        "Failed Creation Job left a published Project");

    std::filesystem::remove_all(root);
    std::cout << "ProjectCreationJob tests passed\n";
    return 0;
}
