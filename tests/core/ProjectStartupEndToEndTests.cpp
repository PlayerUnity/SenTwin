#include "../../src/core/EditorCommandLine.h"
#include "../../src/core/EditorStartupProjectSelector.h"
#include "../../src/core/ProjectDescriptor.h"
#include "../../src/core/RecentProjectsStore.h"
#include "../../src/core/Utf8Path.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

namespace {

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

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

std::filesystem::path create_project(
    const std::filesystem::path& directory,
    const std::string& name,
    const std::string& uuid,
    uint32_t format_version = 1) {
    std::filesystem::create_directories(directory);
    sentwin::core::ProjectDescriptor descriptor;
    descriptor.format_version = format_version;
    descriptor.engine_version = "0.1.0";
    descriptor.project_name = name;
    descriptor.project_uuid = uuid;
    const auto file = directory / (name + ".project");
    std::string error;
    require(sentwin::core::ProjectDescriptorSerializer::save(
        file, descriptor, &error), error.c_str());
    return file;
}

struct StartupResult {
    sentwin::core::EditorCommandLineResult command_line;
    sentwin::core::RecentProjectsLoadResult recent{
        sentwin::core::RecentProjectsStore{}};
    sentwin::core::EditorStartupProjectResult selection;
};

StartupResult run_startup(
    const std::vector<std::string>& arguments,
    const std::filesystem::path& recent_file,
    const std::filesystem::path& development_root = {},
    bool allow_development = false) {
    using namespace sentwin::core;
    StartupResult result;
    result.command_line = EditorCommandLine::parse_arguments(arguments);
    if (!result.command_line.success()) return result;
    result.recent = RecentProjectsStore::load(recent_file);
    EditorStartupProjectRequest request;
    if (result.command_line.project_specified)
        request.command_line_project = result.command_line.project_file;
    request.recent_project =
        result.recent.store.last_successful_project_file();
    if (!development_root.empty()) request.development_root = development_root;
    request.allow_development_compatibility = allow_development;
    result.selection = EditorStartupProjectSelector::select(request);
    return result;
}

} // namespace

int main() {
    using namespace sentwin::core;
    const auto root = std::filesystem::temp_directory_path() /
        std::filesystem::path(u8"SenTwin 完整启动 测试");
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    const auto recent_file = root / "User Settings/RecentProjects.json";

    const auto valid_project = create_project(
        root / "Valid Project", "Valid",
        "11111111-2222-4333-8444-555555555555");
    const auto valid = run_startup(
        {"--project", sentwin::core::path_to_utf8(valid_project)}, recent_file);
    require(valid.command_line.success() && valid.selection.success &&
            valid.selection.source == EditorProjectSource::CommandLine &&
            valid.selection.context.project_file ==
                std::filesystem::weakly_canonical(valid_project),
        "--project did not open a valid Project end-to-end");

    {
        CurrentPathGuard restore;
        std::filesystem::current_path(valid_project.parent_path());
        const auto relative = run_startup(
            {"--project=Valid.project"}, recent_file);
        require(relative.selection.success &&
                relative.selection.context.project_file ==
                    std::filesystem::weakly_canonical(valid_project),
            "Relative --project path did not resolve through ProjectLoader");
    }

    const auto unicode_project = create_project(
        root / std::filesystem::path(u8"中文 项目目录"), "Unicode",
        "aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee");
    const auto unicode = run_startup(
        {"--project", sentwin::core::path_to_utf8(unicode_project)}, recent_file);
    require(unicode.selection.success &&
            unicode.selection.context.project_root == unicode_project.parent_path(),
        "Unicode Project path did not open");

    const auto missing = run_startup(
        {"--project", sentwin::core::path_to_utf8(root / "Missing.project")},
        recent_file, root / "Development", true);
    require(!missing.selection.success &&
            missing.selection.load_failure.error ==
                ProjectLoadError::ProjectFileMissing,
        "Missing explicit Project did not fail without fallback");

    const auto damaged_file = root / "Damaged/Damaged.project";
    std::filesystem::create_directories(damaged_file.parent_path());
    std::ofstream(damaged_file, std::ios::binary) << "{ damaged json";
    const auto damaged = run_startup(
        {"--project", sentwin::core::path_to_utf8(damaged_file)}, recent_file);
    require(!damaged.selection.success &&
            damaged.selection.load_failure.error ==
                ProjectLoadError::ProjectFileInvalid,
        "Damaged .project classification is incorrect");

    const auto incompatible_file = create_project(
        root / "Incompatible", "Incompatible",
        "12345678-1234-4234-8234-123456789abc", 99);
    const auto incompatible = run_startup(
        {"--project", sentwin::core::path_to_utf8(incompatible_file)}, recent_file);
    require(!incompatible.selection.success &&
            incompatible.selection.load_failure.error ==
                ProjectLoadError::UnsupportedFormatVersion,
        "Unsupported FormatVersion classification is incorrect");

    const auto readonly_file = create_project(
        root / "Read Only Project", "ReadOnly",
        "87654321-4321-4321-8321-cba987654321");
    const auto readonly_initial = ProjectLoader::load(readonly_file);
    require(readonly_initial.success, "Cannot prepare read-only fixture");
    std::filesystem::permissions(
        readonly_initial.context.logs_root,
        std::filesystem::perms::owner_read |
            std::filesystem::perms::owner_exec |
            std::filesystem::perms::group_read |
            std::filesystem::perms::group_exec |
            std::filesystem::perms::others_read |
            std::filesystem::perms::others_exec,
        std::filesystem::perm_options::replace);
    const auto readonly = run_startup(
        {"--project", sentwin::core::path_to_utf8(readonly_file)}, recent_file);
    require(!readonly.selection.success &&
            readonly.selection.load_failure.error ==
                ProjectLoadError::PermissionDenied,
        "Non-writable Project directory was not rejected");
    std::filesystem::permissions(
        readonly_initial.context.logs_root,
        std::filesystem::perms::owner_all,
        std::filesystem::perm_options::add);

    RecentProjectsStore recent_store;
    require(recent_store.record_successful_load(valid.selection.loaded_project),
        "Cannot record successful Project for restore test");
    std::string store_error;
    require(recent_store.save(recent_file, &store_error), store_error.c_str());
    const auto restored = run_startup({}, recent_file);
    require(restored.selection.success &&
            restored.selection.source == EditorProjectSource::RecentProject &&
            restored.selection.context.project_uuid ==
                valid.selection.context.project_uuid,
        "Recent Project was not restored through ProjectLoader");

    std::filesystem::remove(valid_project);
    const auto compatibility = run_startup(
        {}, recent_file, root / "Development Compatibility", true);
    require(compatibility.selection.success &&
            compatibility.selection.source ==
                EditorProjectSource::DevelopmentCompatibility &&
            !compatibility.selection.warning.empty() &&
            !compatibility.recent.store.entries().empty() &&
            !compatibility.recent.store.entries().front().path_available,
        "Invalid recent Project did not use Development Compatibility");

    const auto non_project_cwd = root / "Unrelated Working Directory";
    std::filesystem::create_directories(non_project_cwd);
    {
        CurrentPathGuard restore;
        std::filesystem::current_path(non_project_cwd);
        const auto arbitrary = run_startup(
            {"--project", sentwin::core::path_to_utf8(unicode_project)},
            recent_file);
        require(arbitrary.selection.success &&
                arbitrary.selection.context.project_file ==
                    std::filesystem::weakly_canonical(unicode_project) &&
                std::filesystem::current_path() == non_project_cwd,
            "Formal Project startup depends on a Project working directory");
    }

    std::filesystem::remove_all(root);
    std::cout << "Project startup end-to-end tests passed\n";
    return 0;
}
