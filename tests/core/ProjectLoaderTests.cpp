#include "../../src/core/ProjectLoader.h"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

void write_project(
    const std::filesystem::path& path,
    const std::filesystem::path& assets = "Assets",
    const std::string& uuid = "11111111-2222-4333-8444-555555555555",
    const std::string& engine_version = "0.1.0",
    uint32_t format_version = 1) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    const std::u8string assets_utf8 = assets.generic_u8string();
    const std::string assets_json(
        reinterpret_cast<const char*>(assets_utf8.data()),
        assets_utf8.size());
    stream << "{\n"
           << "  \"format_version\": " << format_version << ",\n"
           << "  \"engine_version\": \"" << engine_version << "\",\n"
           << "  \"project_name\": \"Factory\",\n"
           << "  \"project_uuid\": \"" << uuid << "\",\n"
           << "  \"assets_directory\": \"" << assets_json << "\",\n"
           << "  \"library_directory\": \"Library\",\n"
           << "  \"logs_directory\": \"Logs\",\n"
           << "  \"temp_directory\": \"Temp\",\n"
           << "  \"project_settings_directory\": \"ProjectSettings\"\n"
           << "}\n";
}

} // namespace

int main() {
    const auto test_root = std::filesystem::temp_directory_path() /
        std::filesystem::path(u8"SenTwinProjectLoader测试");
    std::filesystem::remove_all(test_root);

    const auto normal_file = test_root / "Factory/Factory.project";
    write_project(normal_file);
    const auto loaded = sentwin::core::ProjectLoader::load(normal_file);
    require(loaded.success, loaded.message.c_str());
    require(loaded.context.project_file.is_absolute(),
            "ProjectFile must be absolute");
    require(loaded.context.assets_root ==
                loaded.context.project_root / "Assets",
            "AssetsRoot mapping is invalid");
    require(loaded.context.project_name == "Factory" &&
                loaded.context.project_uuid ==
                    "11111111-2222-4333-8444-555555555555",
            "Project identity mapping is invalid");
    require(std::filesystem::is_directory(loaded.context.assets_root) &&
                std::filesystem::is_directory(loaded.context.library_root) &&
                std::filesystem::is_directory(loaded.context.logs_root) &&
                std::filesystem::is_directory(loaded.context.temp_root) &&
                std::filesystem::is_directory(
                    loaded.context.project_settings_root),
            "Missing Project runtime directories were not created");

    const auto unicode_file = test_root /
        std::filesystem::path(u8"中文项目/数字孪生.project");
    write_project(unicode_file);
    const auto unicode = sentwin::core::ProjectLoader::load(unicode_file);
    require(unicode.success, "Unicode Project path must load");
    require(unicode.context.project_root.filename() ==
                std::filesystem::path(u8"中文项目"),
            "Unicode ProjectRoot was not preserved");

    const auto missing = sentwin::core::ProjectLoader::load(
        test_root / "Missing.project");
    require(!missing.success, "Missing Project file must fail");
    require(missing.error ==
                sentwin::core::ProjectLoadError::ProjectFileMissing,
            "Missing Project file classification is invalid");

    const auto damaged_file = test_root / "Damaged/Damaged.project";
    std::filesystem::create_directories(damaged_file.parent_path());
    std::ofstream(damaged_file) << "{ invalid json";
    const auto damaged = sentwin::core::ProjectLoader::load(damaged_file);
    require(!damaged.success, "Damaged Project JSON must fail");
    require(damaged.error ==
                sentwin::core::ProjectLoadError::ProjectFileInvalid &&
                !damaged.underlying_error.empty(),
            "Damaged Project classification or diagnostic is invalid");

    const auto escaping_file = test_root / "Escaping/Escaping.project";
    write_project(escaping_file, "../Outside");
    const auto escaping = sentwin::core::ProjectLoader::load(escaping_file);
    require(!escaping.success, "Escaping Project directory must fail");
    require(escaping.error ==
                sentwin::core::ProjectLoadError::UnsafeProjectPath,
            "Unsafe Project path classification is invalid");

    const auto occupied_file = test_root / "Occupied/Occupied.project";
    write_project(occupied_file);
    std::ofstream(occupied_file.parent_path() / "Library") << "occupied";
    const auto occupied = sentwin::core::ProjectLoader::load(occupied_file);
    require(!occupied.success, "Directory path occupied by a file must fail");
    require(occupied.error ==
                sentwin::core::ProjectLoadError::RequiredDirectoryFailed &&
                occupied.related_path == occupied_file.parent_path() / "Library",
            "Occupied directory error must contain the affected path");

    const auto readonly_file = test_root / "ReadOnly/ReadOnly.project";
    write_project(readonly_file);
    const auto readonly_logs = readonly_file.parent_path() / "Logs";
    std::filesystem::create_directories(readonly_logs);
    std::filesystem::permissions(
        readonly_logs,
        std::filesystem::perms::owner_read |
            std::filesystem::perms::owner_exec |
            std::filesystem::perms::group_read |
            std::filesystem::perms::group_exec |
            std::filesystem::perms::others_read |
            std::filesystem::perms::others_exec,
        std::filesystem::perm_options::replace);
    const auto readonly = sentwin::core::ProjectLoader::load(readonly_file);
    require(!readonly.success, "Non-writable runtime directory must fail");
    require(readonly.error == sentwin::core::ProjectLoadError::PermissionDenied &&
                readonly.related_path == readonly_logs,
            "Permission error must contain the affected directory");
    std::filesystem::permissions(
        readonly_logs, std::filesystem::perms::owner_all,
        std::filesystem::perm_options::add);

    const auto unicode_directories_file = test_root /
        std::filesystem::path(u8"中文目录/项目.project");
    write_project(unicode_directories_file, u8"资源");
    const auto unicode_directories =
        sentwin::core::ProjectLoader::load(unicode_directories_file);
    require(unicode_directories.success,
            "Unicode runtime directories must be supported");
    require(std::filesystem::is_directory(
                unicode_directories.context.assets_root),
            "Unicode Assets directory was not created");

    const auto version_file = test_root / "Version/Version.project";
    write_project(version_file, "Assets",
        "11111111-2222-4333-8444-555555555555", "0.1.0", 99);
    const auto version = sentwin::core::ProjectLoader::load(version_file);
    require(version.error ==
                sentwin::core::ProjectLoadError::UnsupportedFormatVersion,
            "Unsupported format version classification is invalid");

    const auto uuid_file = test_root / "Uuid/Uuid.project";
    write_project(uuid_file, "Assets", "not-a-uuid");
    const auto uuid = sentwin::core::ProjectLoader::load(uuid_file);
    require(uuid.error == sentwin::core::ProjectLoadError::InvalidProjectUuid,
            "Invalid UUID classification is invalid");

    const auto engine_file = test_root / "Engine/Engine.project";
    write_project(engine_file, "Assets",
        "11111111-2222-4333-8444-555555555555", "9.0.0");
    const auto engine = sentwin::core::ProjectLoader::load(engine_file);
    require(engine.error ==
                sentwin::core::ProjectLoadError::EngineVersionMismatch,
            "Engine version mismatch classification is invalid");

    const auto warning_engine_file = test_root /
        "EngineWarning/EngineWarning.project";
    write_project(warning_engine_file, "Assets",
        "11111111-2222-4333-8444-555555555555", "0.1.1");
    const auto warning_engine = sentwin::core::ProjectLoader::load(
        warning_engine_file);
    require(warning_engine.success,
        "Patch version warning was incorrectly rejected by ProjectLoader");

    std::filesystem::remove_all(test_root);
    std::cout << "ProjectLoader tests passed\n";
    return 0;
}
