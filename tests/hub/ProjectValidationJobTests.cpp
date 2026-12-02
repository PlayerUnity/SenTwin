#include "../../src/hub/ProjectValidationJob.h"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <thread>

namespace {

std::filesystem::path create_project(
    const std::filesystem::path& root,
    std::string name,
    std::string uuid,
    bool create_directories = true) {
    sentwin::core::ProjectDescriptor descriptor;
    descriptor.project_name = std::move(name);
    descriptor.project_uuid = std::move(uuid);
    descriptor.engine_version = "0.1.0";
    std::filesystem::create_directories(root);
    const auto project_file = root / "Project.project";
    std::string error;
    assert(sentwin::core::ProjectDescriptorSerializer::save(
        project_file, descriptor, &error));
    if (create_directories) {
        for (const auto& directory : {
                 descriptor.assets_directory,
                 descriptor.library_directory,
                 descriptor.logs_directory,
                 descriptor.temp_directory,
                 descriptor.project_settings_directory})
            std::filesystem::create_directories(root / directory);
    }
    return project_file;
}

std::vector<sentwin::hub::ProjectValidationResult> wait_for_results(
    sentwin::hub::ProjectValidationJob& job,
    size_t expected_count) {
    std::vector<sentwin::hub::ProjectValidationResult> results;
    for (int attempt = 0; attempt < 200 && results.size() < expected_count;
         ++attempt) {
        auto ready = job.take_ready_results();
        results.insert(results.end(),
            std::make_move_iterator(ready.begin()),
            std::make_move_iterator(ready.end()));
        if (results.size() < expected_count)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return results;
}

} // namespace

int main() {
    using namespace sentwin::hub;
    const auto root = std::filesystem::temp_directory_path() /
        "SenTwinProjectValidationJobTests";
    std::filesystem::remove_all(root);
    const auto valid_project = create_project(
        root / "Valid", "Valid",
        "11111111-1111-1111-1111-111111111111");
    const auto incomplete_project = create_project(
        root / "Incomplete", "Incomplete",
        "22222222-2222-2222-2222-222222222222", false);

    {
        ProjectValidationJob job;
        job.start({"valid", valid_project, 1});
        const auto results = wait_for_results(job, 1);
        assert(results.size() == 1);
        assert(results[0].state == ProjectValidationJobState::Completed);
        assert(results[0].load_result.success);
    }

    {
        ProjectValidationJob job;
        job.start({"invalid", incomplete_project, 2});
        const auto results = wait_for_results(job, 1);
        assert(results.size() == 1);
        assert(results[0].state == ProjectValidationJobState::Failed);
        assert(!results[0].load_result.success);
        assert(!std::filesystem::exists(
            incomplete_project.parent_path() / "Assets"));
    }

    auto delayed_validator = [](const std::filesystem::path& path) {
        if (path.filename() == "Slow.project")
            std::this_thread::sleep_for(std::chrono::milliseconds(80));
        sentwin::core::ProjectLoadResult result;
        result.success = true;
        result.context.project_file = path;
        return result;
    };

    {
        ProjectValidationJob job(delayed_validator);
        const auto ticket = job.start({"cancel", "Slow.project", 3});
        ticket->cancel();
        const auto results = wait_for_results(job, 1);
        assert(results.size() == 1);
        assert(results[0].state == ProjectValidationJobState::Cancelled);
    }

    {
        ProjectValidationJob job(delayed_validator);
        job.start({"old", "Slow.project", 10});
        job.start({"new", "Fast.project", 11});
        const auto results = wait_for_results(job, 2);
        assert(results.size() == 2);
        bool current_accepted = false;
        bool stale_rejected = false;
        for (const auto& result : results) {
            if (result.request.generation == 11) {
                current_accepted = project_validation_result_is_current(
                    result, 11, "new");
            } else {
                stale_rejected = !project_validation_result_is_current(
                    result, 11, "new");
            }
        }
        assert(current_accepted);
        assert(stale_rejected);
    }

    std::filesystem::remove_all(root);
    std::cout << "ProjectValidationJob tests passed\n";
    return 0;
}
