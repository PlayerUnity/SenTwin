#include "../../src/core/EditorStartupProjectSelector.h"
#include "../../src/core/ProjectDescriptor.h"

#include <filesystem>
#include <iostream>

namespace {
class CurrentPathGuard {
public:
    CurrentPathGuard() : original_(std::filesystem::current_path()) {}
    ~CurrentPathGuard() {
        std::error_code error;
        std::filesystem::current_path(original_, error);
    }
private:
    std::filesystem::path original_;
};

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

std::filesystem::path make_project(
    const std::filesystem::path& root,
    const char* name,
    const char* uuid) {
    const auto directory = root / name;
    std::filesystem::create_directories(directory);
    sentwin::core::ProjectDescriptor descriptor;
    descriptor.engine_version = "0.1.0";
    descriptor.project_name = name;
    descriptor.project_uuid = uuid;
    const auto file = directory / (std::string(name) + ".project");
    std::string error;
    require(sentwin::core::ProjectDescriptorSerializer::save(
                file, descriptor, &error),
            "Cannot create Project selection fixture");
    return file;
}
}

int main() {
    using namespace sentwin::core;
    const auto root = std::filesystem::temp_directory_path() /
        "SenTwinStartupProjectSelectorTests";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    const auto explicit_project = make_project(root, "Explicit",
        "11111111-2222-4333-8444-555555555555");
    const auto recent_project = make_project(root, "Recent",
        "aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee");

    EditorStartupProjectRequest explicit_request;
    explicit_request.command_line_project = explicit_project;
    explicit_request.recent_project = recent_project;
    explicit_request.development_root = root / "Development";
    explicit_request.allow_development_compatibility = true;
    const auto explicit_result = EditorStartupProjectSelector::select(
        explicit_request);
    require(explicit_result.success && explicit_result.source ==
                EditorProjectSource::CommandLine &&
                explicit_result.context.project_file ==
                    std::filesystem::absolute(explicit_project).lexically_normal(),
            "Command-line Project did not have highest priority");

    // A formal absolute .project launch must resolve identically regardless
    // of the process Current Working Directory.
    const auto arbitrary_a = root / "WorkingDirectoryA";
    const auto arbitrary_b = root / "WorkingDirectoryB/Nested";
    std::filesystem::create_directories(arbitrary_a);
    std::filesystem::create_directories(arbitrary_b);
    EditorStartupProjectResult from_a;
    EditorStartupProjectResult from_b;
    bool working_directory_unchanged = false;
    {
        CurrentPathGuard restore;
        std::filesystem::current_path(arbitrary_a);
        from_a = EditorStartupProjectSelector::select(explicit_request);
        std::filesystem::current_path(arbitrary_b);
        from_b = EditorStartupProjectSelector::select(explicit_request);
        working_directory_unchanged =
            std::filesystem::current_path() == arbitrary_b;
    }
    require(from_a.success && from_b.success &&
            from_a.context.project_file == from_b.context.project_file &&
            from_a.context.project_root == from_b.context.project_root &&
            from_a.context.assets_root == from_b.context.assets_root &&
            from_a.context.library_root == from_b.context.library_root &&
            from_a.context.logs_root == from_b.context.logs_root &&
            working_directory_unchanged,
        "Formal Project startup depends on Current Working Directory");

    explicit_request.command_line_project = root / "Missing.project";
    const auto explicit_failure = EditorStartupProjectSelector::select(
        explicit_request);
    require(!explicit_failure.success &&
                explicit_failure.source == EditorProjectSource::None,
            "Explicit Project failure incorrectly fell back");

    EditorStartupProjectRequest recent_request;
    recent_request.recent_project = recent_project;
    recent_request.development_root = root / "Development";
    recent_request.allow_development_compatibility = true;
    const auto recent_result = EditorStartupProjectSelector::select(recent_request);
    require(recent_result.success && recent_result.source ==
                EditorProjectSource::RecentProject,
            "Recent Project did not have second priority");

    recent_request.recent_project = root / "Gone.project";
    const auto development_result =
        EditorStartupProjectSelector::select(recent_request);
    require(development_result.success && development_result.source ==
                EditorProjectSource::DevelopmentCompatibility &&
                !development_result.warning.empty(),
            "Invalid recent Project did not warn and use development fallback");

    EditorStartupProjectRequest packaged_request;
    packaged_request.development_root = root / "InstallRoot";
    packaged_request.allow_development_compatibility = false;
    const auto packaged_result =
        EditorStartupProjectSelector::select(packaged_request);
    require(!packaged_result.success && packaged_result.source ==
                EditorProjectSource::None,
            "Packaged Editor incorrectly used InstallationRoot as a Project");

    const auto state_file = root / "UserData/LastProject.txt";
    std::string store_error;
    require(LastProjectStore::save(state_file, recent_project, &store_error),
            "Cannot save last Project record");
    const auto restored = LastProjectStore::load(state_file, &store_error);
    require(restored && *restored == recent_project,
            "Last Project record did not roundtrip");

    std::filesystem::remove_all(root);
    std::cout << "Editor startup Project selector tests passed\n";
    return 0;
}
