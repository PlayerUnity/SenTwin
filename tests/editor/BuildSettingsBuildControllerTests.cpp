#include "editor/BuildSettingsBuildController.h"
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace sentwin;

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
std::optional<editor::BuildSettingsBuildCompletion> finish(
    editor::BuildSettingsBuildController& controller, const std::string& project) {
    for (int attempt = 0; attempt < 1000; ++attempt) {
        if (auto result = controller.poll(project)) return result;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    throw std::runtime_error("Build worker did not finish");
}
build::PlayerBuildRequest invalid_request(std::string project) {
    build::PlayerBuildRequest request;
    request.data.dependency_request.project.project_uuid = std::move(project);
    return request;
}
}

int main() {
    try {
        build::PlayerBuildResult valid;
        valid.project_uuid = "A"; valid.build_generation = 5;
        valid.output_directory = "C:/Builds/A";
        require(editor::player_build_can_run(valid, true, false, "A", 5), "Successful current build must be runnable");
        require(!editor::player_build_can_run(valid, false, false, "A", 5), "Build-only cannot run");
        require(!editor::player_build_can_run(valid, true, true, "A", 5), "Cancelled build cannot run");
        require(!editor::player_build_can_run(valid, true, false, "B", 5), "Old project cannot run");
        require(!editor::player_build_can_run(valid, true, false, "A", 6), "Old generation cannot run");
        valid.status = build::PlayerBuildStatus::ValidationFailed;
        require(!editor::player_build_can_run(valid, true, false, "A", 5), "Failed build cannot run old output");

        editor::BuildSettingsBuildController controller;
        require(controller.start(invalid_request("A"), true), "Start failed");
        require(!controller.start(invalid_request("A"), true), "Duplicate click must be rejected");
        auto failed = finish(controller, "A");
        require(failed && !failed->result.success() && !failed->run_requested,
            "Invalid request must fail without launch");
        require(controller.start(invalid_request("A"), true), "Retry after failure failed");
        controller.cancel();
        auto cancelled = finish(controller, "A");
        require(cancelled && cancelled->result.status == build::PlayerBuildStatus::Cancelled &&
            !cancelled->run_requested, "Cancellation must not publish/run");
        require(controller.start(invalid_request("A"), true), "Start for project switch failed");
        controller.project_closed();
        auto expired = finish(controller, "B");
        require(expired && expired->result.status == build::PlayerBuildStatus::AsyncResultExpired &&
            !expired->run_requested && !controller.last_completion(),
            "Project switch must discard previous result");
        require(controller.start(invalid_request("B"), false), "New project must be independent");
        auto other = finish(controller, "B");
        require(other && !other->run_requested && other->result.project_uuid == "B",
            "New project result identity");
        std::cout << "BuildSettingsBuildController: 12 checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "BuildSettingsBuildController: " << error.what() << '\n';
        return 1;
    }
}
