#include "../../src/hub/HubProjectController.h"
#include "../../src/core/Utf8Path.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <thread>

namespace {

void touch(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).put('\0');
}

} // namespace

int main() {
    using sentwin::core::path_to_utf8;
    using sentwin::hub::HubProjectController;
    using sentwin::hub::HubProjectValidationState;

    const auto root = std::filesystem::temp_directory_path() /
        L"SenTwin Hub Controller \u4e2d\u6587 Tests";
    std::filesystem::remove_all(root);
    const auto recent_file = root / "User/RecentProjects.json";
    const auto newest_file = root / L"\u6570\u5b57\u5b6a\u751f/Factory.project";
    const auto older_file = root / "Older/Plant.project";
    const auto missing_file = root / "Missing/Gone.project";
    touch(newest_file);
    touch(older_file);
    std::filesystem::create_directories(recent_file.parent_path());

    const std::string chinese_name =
        "\xE6\x95\xB0\xE5\xAD\x97\xE5\xAD\xAA\xE7\x94\x9F";
    const std::string uuid_new = "11111111-1111-1111-1111-111111111111";
    const std::string uuid_old = "22222222-2222-2222-2222-222222222222";
    const std::string uuid_missing = "33333333-3333-3333-3333-333333333333";
    nlohmann::json projects = nlohmann::json::array({
        {{"project_name", "Older"}, {"project_uuid", uuid_old},
         {"project_file", path_to_utf8(older_file)}, {"last_opened_time", 20},
         {"engine_version", "0.1.0"}, {"path_available", true}},
        {{"project_name", chinese_name}, {"project_uuid", uuid_new},
         {"project_file", path_to_utf8(newest_file)}, {"last_opened_time", 30},
         {"engine_version", "0.1.0"}, {"path_available", false}},
        {{"project_name", "Duplicate UUID"}, {"project_uuid", uuid_new},
         {"project_file", path_to_utf8(root / "Duplicate.project")},
         {"last_opened_time", 10}, {"engine_version", "0.1.0"},
         {"path_available", false}},
        {{"project_name", "Duplicate Path"},
         {"project_uuid", "44444444-4444-4444-4444-444444444444"},
         {"project_file", path_to_utf8(newest_file)}, {"last_opened_time", 5},
         {"engine_version", "0.1.0"}, {"path_available", true}},
        {{"project_name", "Missing"}, {"project_uuid", uuid_missing},
         {"project_file", path_to_utf8(missing_file)}, {"last_opened_time", 15},
         {"engine_version", "0.1.0"}, {"path_available", true}},
    });
    std::ofstream(recent_file, std::ios::binary) << nlohmann::json{
        {"format_version", 1},
        {"last_successful_project_uuid", uuid_new},
        {"last_successful_project_file", path_to_utf8(newest_file)},
        {"projects", projects}}.dump(2);

    HubProjectController controller;
    const auto status = controller.load(recent_file);
    assert(!status.damaged);
    assert(controller.projects().size() == 3);
    assert(controller.projects()[0].project_uuid == uuid_new);
    assert(controller.projects()[1].project_uuid == uuid_old);
    assert(controller.projects()[2].project_uuid == uuid_missing);
    assert(controller.projects()[2].validation_state ==
        HubProjectValidationState::PathMissing);

    controller.set_search_query("factory");
    assert(controller.visible_projects().empty());
    controller.set_search_query("older");
    assert(controller.visible_projects().size() == 1);
    controller.set_search_query(chinese_name);
    assert(controller.visible_projects().size() == 1);
    controller.set_search_query({});
    assert(controller.visible_projects().size() == 3);

    assert(controller.select_project(uuid_old));
    assert(controller.selected_project() != nullptr);
    std::string error;
    assert(controller.remove_from_list(uuid_old, &error));
    assert(controller.selected_project() == nullptr);
    assert(std::filesystem::is_regular_file(older_file));
    assert(controller.projects().size() == 2);

    sentwin::core::ProjectLoadResult added;
    added.success = true;
    added.context.project_name = "Added";
    added.context.project_uuid = "55555555-5555-5555-5555-555555555555";
    added.context.project_file = root / "Added/Added.project";
    added.descriptor.engine_version = "0.1.0";
    touch(added.context.project_file);
    assert(controller.add_project(added, &error));
    assert(controller.projects().front().project_uuid ==
        added.context.project_uuid);

    std::filesystem::remove(newest_file);
    assert(controller.refresh(&error));
    const auto missing_after_refresh = std::find_if(
        controller.projects().begin(), controller.projects().end(),
        [&](const auto& project) { return project.project_uuid == uuid_new; });
    assert(missing_after_refresh != controller.projects().end());
    assert(!missing_after_refresh->path_available);

    sentwin::core::ProjectDescriptor relocated_descriptor;
    relocated_descriptor.project_name = "Missing";
    relocated_descriptor.project_uuid = uuid_missing;
    relocated_descriptor.engine_version = "0.1.0";
    const auto relocated_file = root / "Relocated/Missing.project";
    std::filesystem::create_directories(relocated_file.parent_path());
    assert(sentwin::core::ProjectDescriptorSerializer::save(
        relocated_file, relocated_descriptor, &error));
    for (const auto& directory : {
             relocated_descriptor.assets_directory,
             relocated_descriptor.library_directory,
             relocated_descriptor.logs_directory,
             relocated_descriptor.temp_directory,
             relocated_descriptor.project_settings_directory})
        std::filesystem::create_directories(
            relocated_file.parent_path() / directory);
    assert(controller.request_relocation(
        uuid_missing, relocated_file, &error));
    for (int attempt = 0;
         attempt < 200 && controller.active_validation_count() > 0;
         ++attempt) {
        controller.poll_validation_results();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    controller.poll_validation_results();
    const auto relocated = std::find_if(
        controller.projects().begin(), controller.projects().end(),
        [&](const auto& project) {
            return project.project_uuid == uuid_missing;
        });
    assert(relocated != controller.projects().end());
    assert(relocated->project_file ==
        std::filesystem::absolute(relocated_file).lexically_normal());
    assert(relocated->path_available);
    const auto relocation_result = controller.take_relocation_result();
    assert(relocation_result && relocation_result->status ==
        sentwin::hub::HubProjectRelocationStatus::Relocated);
    const auto relocated_recent = std::find_if(
        controller.recent_projects().entries().begin(),
        controller.recent_projects().entries().end(),
        [&](const auto& entry) { return entry.project_uuid == uuid_missing; });
    assert(relocated_recent != controller.recent_projects().entries().end());
    assert(relocated_recent->last_opened_time == 15);

    sentwin::core::ProjectDescriptor other_descriptor;
    other_descriptor.project_name = "Another Project";
    other_descriptor.project_uuid =
        "99999999-9999-4999-8999-999999999999";
    other_descriptor.engine_version = "0.1.0";
    const auto other_file = root / "Another/Another.project";
    std::filesystem::create_directories(other_file.parent_path());
    assert(sentwin::core::ProjectDescriptorSerializer::save(
        other_file, other_descriptor, &error));
    for (const auto& directory : {other_descriptor.assets_directory,
             other_descriptor.library_directory,
             other_descriptor.logs_directory,
             other_descriptor.temp_directory,
             other_descriptor.project_settings_directory})
        std::filesystem::create_directories(
            other_file.parent_path() / directory);
    assert(controller.request_relocation(
        uuid_missing, other_file, &error));
    for (int attempt = 0;
         attempt < 200 && controller.active_validation_count() > 0;
         ++attempt) {
        controller.poll_validation_results();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    controller.poll_validation_results();
    const auto mismatch = controller.take_relocation_result();
    assert(mismatch && mismatch->status ==
        sentwin::hub::HubProjectRelocationStatus::UuidMismatch);
    assert(mismatch->candidate.context.project_uuid ==
        other_descriptor.project_uuid);
    const auto original_after_mismatch = std::find_if(
        controller.projects().begin(), controller.projects().end(),
        [&](const auto& project) {
            return project.project_uuid == uuid_missing;
        });
    assert(original_after_mismatch != controller.projects().end());
    assert(original_after_mismatch->project_file ==
        std::filesystem::absolute(relocated_file).lexically_normal());
    assert(controller.add_project(mismatch->candidate, &error));
    assert(controller.projects().front().project_uuid ==
        other_descriptor.project_uuid);

    std::filesystem::remove_all(root);
    std::cout << "HubProjectController tests passed\n";
    return 0;
}
