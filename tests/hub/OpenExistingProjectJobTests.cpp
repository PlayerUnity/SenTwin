#include "../../src/hub/OpenExistingProjectJob.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

namespace {
void require(bool value, const char* message) {
    if (!value) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

std::optional<sentwin::hub::OpenExistingProjectResult> wait_for(
    sentwin::hub::OpenExistingProjectJob& job) {
    for (int attempt = 0; attempt < 500; ++attempt) {
        if (auto result = job.take_ready_result()) return result;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return std::nullopt;
}

std::filesystem::path create_project(const std::filesystem::path& root) {
    sentwin::core::ProjectDescriptor descriptor;
    descriptor.project_name = "数字孪生 Project";
    descriptor.project_uuid = "79d0fb3d-c5cb-4a34-8e43-df5a62748bf4";
    descriptor.engine_version = "0.1.0";
    std::filesystem::create_directories(root);
    const auto file = root / "数字 孪生.project";
    std::string error;
    require(sentwin::core::ProjectDescriptorSerializer::save(
        file, descriptor, &error), "Could not create Project descriptor");
    for (const auto& directory : {descriptor.assets_directory,
             descriptor.library_directory, descriptor.logs_directory,
             descriptor.temp_directory,
             descriptor.project_settings_directory})
        std::filesystem::create_directories(root / directory);
    return file;
}
}

int main() {
    const auto root = std::filesystem::temp_directory_path() /
        L"SenTwin Open Existing 中文 Tests";
    std::filesystem::remove_all(root);
    const auto project_file = create_project(root / L"Project With 空格");

    std::error_code relative_error;
    const auto relative = std::filesystem::relative(
        project_file, std::filesystem::current_path(), relative_error);
    const auto requested_file = relative_error || relative.empty()
        ? project_file : relative;
    require(!requested_file.empty(), "Relative Project test path is empty");
    sentwin::hub::OpenExistingProjectJob job;
    require(job.start(requested_file),
        "Open Existing Job did not accept a Project file");
    const auto opened = wait_for(job);
    require(opened && opened->load_result.success,
        "Unicode/space Project did not pass full background loading");
    require(opened->load_result.context.project_file.is_absolute(),
        "Relative Project path was not normalized to absolute");

    const auto damaged_root = root / "Damaged";
    std::filesystem::create_directories(damaged_root);
    const auto damaged_file = damaged_root / "Damaged.project";
    std::ofstream(damaged_file) << "{broken";
    sentwin::hub::OpenExistingProjectJob damaged_job;
    require(damaged_job.start(damaged_file),
        "Damaged Project Job did not start");
    const auto damaged = wait_for(damaged_job);
    require(damaged && !damaged->load_result.success &&
            damaged->load_result.error ==
                sentwin::core::ProjectLoadError::ProjectFileInvalid,
        "Damaged Project error type was not preserved");
    require(!std::filesystem::exists(damaged_root / "Assets") &&
            !std::filesystem::exists(damaged_root / "Library"),
        "Failed Open Existing Project created Project directories");

    const auto incomplete_root = root / "Incomplete";
    std::filesystem::create_directories(incomplete_root);
    sentwin::core::ProjectDescriptor incomplete_descriptor;
    incomplete_descriptor.project_name = "Incomplete";
    incomplete_descriptor.project_uuid =
        "44071db4-dddd-49e3-b6fb-249394213809";
    incomplete_descriptor.engine_version = "0.1.0";
    std::string save_error;
    const auto incomplete_file = incomplete_root / "Incomplete.project";
    require(sentwin::core::ProjectDescriptorSerializer::save(
        incomplete_file, incomplete_descriptor, &save_error),
        "Could not create incomplete Project descriptor");
    sentwin::hub::OpenExistingProjectJob incomplete_job;
    require(incomplete_job.start(incomplete_file),
        "Incomplete Project Job did not start");
    const auto incomplete = wait_for(incomplete_job);
    require(incomplete && !incomplete->load_result.success,
        "Incomplete Project unexpectedly loaded");
    require(!std::filesystem::exists(incomplete_root / "Assets") &&
            !std::filesystem::exists(incomplete_root / "Library"),
        "Failed incomplete Project load created runtime directories");

    std::filesystem::remove_all(root);
    std::cout << "OpenExistingProjectJob tests passed\n";
    return 0;
}
