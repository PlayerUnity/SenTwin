#include "core/BuildSettingsService.h"
#include "core/Utf8Path.h"
#include "assets/AssetUuid.h"
#include "assets/registry/AssetRegistryScanner.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace {
using namespace sentwin::core;
using namespace sentwin::assets;
bool require(bool condition, const char* message) {
    if (!condition) std::cerr << "FAILED: " << message << '\n';
    return condition;
}
void write(const std::filesystem::path& path, std::string_view text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << text;
    if (!output) throw std::runtime_error("Cannot prepare test file.");
}
std::string read(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), {}};
}
ProjectContext project(const std::filesystem::path& root, std::string uuid) {
    auto value = ProjectContext::legacy_development(root, "中文产品", std::move(uuid));
    value.assets_root = root / "Assets";
    std::filesystem::create_directories(value.assets_root);
    return value;
}
bool no_temporary_files(const ProjectContext& project) {
    for (const auto& file : std::filesystem::directory_iterator(project.project_settings_root))
        if (file.path().extension() == ".tmp") return false;
    return true;
}
} // namespace

int main() {
    bool passed = true;
    const auto root = std::filesystem::temp_directory_path() /
        path_from_utf8("SenTwin 构建设置 " + generate_asset_uuid());
    try {
        auto a = project(root / path_from_utf8("项目甲"), "project-a");
        auto b = project(root / path_from_utf8("项目乙"), "project-b");
        const auto settings_file = BuildSettingsService::settings_path(a);
        auto loaded = BuildSettingsService::load(a);
        passed &= require(loaded.result.error == BuildSettingsError::MissingFile &&
            !loaded.settings && !std::filesystem::exists(settings_file),
            "Missing settings must remain absent, not silently save defaults");
        auto settings = BuildSettingsService::defaults(a);
        passed &= require(settings.project_uuid == a.project_uuid &&
            settings.target == BuildTarget::WindowsX64 && settings.scenes.empty() &&
            settings.window_width == 1280 && settings.window_height == 720 &&
            BuildSettingsService::save(a, settings).success(),
            "Explicit empty Windows x64 settings should save without creating scenes");

        const auto first_scene = a.assets_root / path_from_utf8("场景/入口.nscene");
        const auto second_scene = a.assets_root / "Scenes/Level.scene";
        const std::string scene_bytes = "{\"version\":5,\"game_objects\":[]}\n";
        write(first_scene, scene_bytes);
        write(second_scene, scene_bytes);
        auto scan = scan_asset_registry(a.assets_root, a.project_uuid);
        const auto first_uuid = scan.registry.uuid_for_relative_path(path_from_utf8("场景/入口.nscene"));
        const auto second_uuid = scan.registry.uuid_for_relative_path("Scenes/Level.scene");
        passed &= require(!scan.has_issues() && first_uuid && second_uuid &&
            scan.registry.size() == 2 && read(first_scene) == scene_bytes,
            "Scene registry must add persistent sidecar UUIDs without changing Scene bytes");
        if (!first_uuid || !second_uuid) throw std::runtime_error("Scene UUID registration failed.");
        settings.scenes = {{*first_uuid, path_from_utf8("Assets/场景/入口.nscene"), true},
            {*second_uuid, "Assets/Scenes/Level.scene", false}};
        settings.startup_scene_uuid = *first_uuid;
        settings.window_width = 1920;
        settings.window_height = 1080;
        passed &= require(BuildSettingsService::save(a, settings).success(), "UTF-8 settings save failed");
        loaded = BuildSettingsService::load(a, &scan.registry);
        passed &= require(loaded.result.success() && loaded.settings == settings &&
            read(settings_file).find("中文产品") != std::string::npos &&
            read(settings_file).find("入口.nscene") != std::string::npos &&
            no_temporary_files(a), "Settings round trip must preserve UTF-8, values and order");
        std::reverse(settings.scenes.begin(), settings.scenes.end());
        passed &= require(BuildSettingsService::save(a, settings).success() &&
            BuildSettingsService::load(a).settings == settings,
            "Reordering Scenes must round trip, independent of startup UUID");

        const auto renamed_scene = a.assets_root / path_from_utf8("新目录/新名称.nscene");
        std::filesystem::create_directories(renamed_scene.parent_path());
        std::filesystem::rename(first_scene, renamed_scene);
        auto old_meta = first_scene; old_meta += ".meta";
        auto new_meta = renamed_scene; new_meta += ".meta";
        std::filesystem::rename(old_meta, new_meta);
        scan = scan_asset_registry(a.assets_root, a.project_uuid);
        loaded = BuildSettingsService::load(a, &scan.registry);
        passed &= require(loaded.result.success() && loaded.settings &&
            loaded.settings->scenes[1].asset_uuid == *first_uuid &&
            loaded.settings->scenes[1].relative_path == path_from_utf8("Assets/新目录/新名称.nscene") &&
            loaded.settings->startup_scene_uuid == *first_uuid &&
            scan.registry.uuid_for_relative_path(path_from_utf8("新目录/新名称.nscene")) == first_uuid,
            "Scene move/rename must resolve by UUID and refresh diagnostic path");
        settings = *loaded.settings;
        passed &= require(BuildSettingsService::save(a, settings).success(), "Refreshed path save failed");
        const auto valid_bytes = read(settings_file);

#ifdef _WIN32
        passed &= require(SetFileAttributesW(settings_file.c_str(), FILE_ATTRIBUTE_READONLY) != 0,
            "Cannot prepare read-only destination");
        auto changed = settings; changed.product_name = "Cannot publish";
        const auto rejected_save = BuildSettingsService::save(a, changed);
        SetFileAttributesW(settings_file.c_str(), FILE_ATTRIBUTE_NORMAL);
        passed &= require(rejected_save.error == BuildSettingsError::IoError &&
            read(settings_file) == valid_bytes && no_temporary_files(a),
            "Atomic replacement failure must preserve original and remove temporary file");
#endif

        auto invalid = settings;
        invalid.scenes.push_back(settings.scenes.front());
        passed &= require(BuildSettingsService::save(a, invalid).error == BuildSettingsError::DuplicateSceneUuid &&
            read(settings_file) == valid_bytes, "Duplicate Scene UUID must not overwrite valid settings");
        invalid = settings; invalid.startup_scene_uuid = "not-in-list";
        passed &= require(BuildSettingsService::validate(a, invalid).error == BuildSettingsError::InvalidStartupScene,
            "Startup UUID outside the ordered Scene table must fail");
        invalid = settings; invalid.scenes[1].enabled = false;
        passed &= require(BuildSettingsService::validate(a, invalid).error == BuildSettingsError::InvalidStartupScene,
            "Disabled startup Scene must fail");
        invalid = settings; invalid.startup_scene_uuid.clear();
        passed &= require(BuildSettingsService::validate(a, invalid).error == BuildSettingsError::InvalidStartupScene,
            "An enabled Scene table must have a startup UUID");
        invalid = settings; invalid.window_width = 0;
        passed &= require(BuildSettingsService::save(a, invalid).error == BuildSettingsError::InvalidData,
            "Zero window dimensions must fail");
        invalid = settings; invalid.target = static_cast<BuildTarget>(255);
        passed &= require(BuildSettingsService::save(a, invalid).error == BuildSettingsError::UnsupportedTarget,
            "Non-Windows-x64 targets must be rejected");
        invalid = settings; invalid.scenes[0].relative_path = "../Outside.scene";
        passed &= require(BuildSettingsService::save(a, invalid).error == BuildSettingsError::InvalidData,
            "Diagnostic Scene paths cannot escape the project");
        invalid = settings; invalid.scenes[0].relative_path = renamed_scene;
        passed &= require(BuildSettingsService::validate(a, invalid).error == BuildSettingsError::InvalidData,
            "Absolute Scene paths cannot be persisted");
        invalid = settings; invalid.product_name = std::string(1, '\xff');
        passed &= require(BuildSettingsService::save(a, invalid).error == BuildSettingsError::InvalidData,
            "Invalid UTF-8 must fail before writing a temporary file");
        auto escaped = a; escaped.project_settings_root = root / "EditorInstallation";
        passed &= require(BuildSettingsService::save(escaped, settings).error == BuildSettingsError::InvalidProject &&
            !std::filesystem::exists(escaped.project_settings_root),
            "Settings destination cannot be redirected outside ProjectRoot");

        auto missing_registry = scan.registry;
        missing_registry.remove_by_uuid(*second_uuid);
        std::vector<BuildSettingsResult> issues;
        auto resolved = settings;
        passed &= require(BuildSettingsService::resolve_scene_paths(a, resolved, missing_registry, &issues).success() &&
            issues.size() == 1 && issues[0].asset_uuid == *second_uuid && resolved.scenes[0] == settings.scenes[0],
            "Missing non-startup Scene must remain available for repair with an issue");
        missing_registry.remove_by_uuid(*first_uuid);
        loaded = BuildSettingsService::load(a, &missing_registry);
        passed &= require(loaded.result.error == BuildSettingsError::SceneMissing && loaded.settings &&
            loaded.settings->startup_scene_uuid == *first_uuid,
            "Missing startup must fail explicitly, never fallback to a path or erase UUID");
        auto wrong_type_registry = scan.registry;
        wrong_type_registry.remove_by_uuid(*first_uuid);
        AssetRegistryEntry wrong_type;
        wrong_type.handle.uuid = *first_uuid;
        wrong_type.type = AssetType::Material;
        wrong_type.relative_path = "Wrong.mat";
        wrong_type_registry.register_asset(wrong_type);
        resolved = settings;
        passed &= require(BuildSettingsService::resolve_scene_paths(a, resolved, wrong_type_registry).error ==
            BuildSettingsError::SceneTypeMismatch, "Startup UUID must actually resolve to a Scene");
        std::filesystem::remove(renamed_scene);
        loaded = BuildSettingsService::load(a, &scan.registry);
        passed &= require(loaded.result.error == BuildSettingsError::SceneMissing,
            "A stale Registry entry cannot hide a deleted Scene file");
        write(renamed_scene, scene_bytes);

        auto document = nlohmann::json::parse(valid_bytes);
        document["scenes"].push_back(document["scenes"][0]);
        write(settings_file, document.dump());
        passed &= require(BuildSettingsService::load(a).result.error == BuildSettingsError::DuplicateSceneUuid,
            "Duplicate UUID in a file must be rejected, not just at save time");
        for (const auto version : {0, 2}) {
            document = nlohmann::json::parse(valid_bytes); document["format_version"] = version;
            const auto bytes = document.dump(); write(settings_file, bytes);
            passed &= require(BuildSettingsService::load(a).result.error == BuildSettingsError::UnsupportedVersion &&
                BuildSettingsService::save(a, settings).error == BuildSettingsError::ExistingFileInvalid &&
                read(settings_file) == bytes, "Old/future formats must remain untouched with an explicit error");
        }
        document = nlohmann::json::parse(valid_bytes); document["window"]["width"] = -1;
        write(settings_file, document.dump());
        passed &= require(BuildSettingsService::load(a).result.error == BuildSettingsError::DamagedFile,
            "Negative numeric JSON data must not wrap into an unsigned dimension");
        document = nlohmann::json::parse(valid_bytes); document["target"] = "Linux";
        write(settings_file, document.dump());
        passed &= require(BuildSettingsService::load(a).result.error == BuildSettingsError::UnsupportedTarget,
            "Unsupported persisted target must be reported explicitly");
        write(settings_file, "{ broken json");
        passed &= require(BuildSettingsService::load(a).result.error == BuildSettingsError::DamagedFile &&
            !BuildSettingsService::load(a).settings &&
            BuildSettingsService::save(a, settings).error == BuildSettingsError::ExistingFileInvalid &&
            read(settings_file) == "{ broken json" && no_temporary_files(a),
            "Damaged files must not yield saveable defaults or be silently overwritten");
        write(settings_file, valid_bytes);

        passed &= require(BuildSettingsService::load(b).result.error == BuildSettingsError::MissingFile &&
            BuildSettingsService::save(b, settings).error == BuildSettingsError::ProjectMismatch,
            "Project A settings must not be loaded or saved as Project B settings");
        auto b_settings = BuildSettingsService::defaults(b);
        passed &= require(BuildSettingsService::save(b, b_settings).success() &&
            BuildSettingsService::load(b).settings == b_settings && read(settings_file) == valid_bytes,
            "Two project settings files must stay independent");
        write(BuildSettingsService::settings_path(b), valid_bytes);
        passed &= require(BuildSettingsService::load(b).result.error == BuildSettingsError::ProjectMismatch &&
            BuildSettingsService::save(b, b_settings).error == BuildSettingsError::ExistingFileInvalid,
            "A copied foreign-project file must fail without being overwritten");
        passed &= require(no_temporary_files(a) && no_temporary_files(b), "Temporary files leaked");

        const auto copied_scene = a.assets_root / "Copied.nscene";
        write(copied_scene, scene_bytes);
        auto copied_meta = copied_scene; copied_meta += ".meta";
        std::filesystem::copy_file(new_meta, copied_meta);
        auto duplicate_scan = scan_asset_registry(a.assets_root, a.project_uuid);
        passed &= require(std::any_of(duplicate_scan.issues.begin(), duplicate_scan.issues.end(),
            [](const auto& issue) { return issue.code == "AssetRegistry.DuplicateUuid"; }),
            "Duplicated Scene sidecar UUID must not silently replace registry identity");
        write(copied_meta, "{broken metadata");
        const auto broken_meta_scan = scan_asset_registry(a.assets_root, a.project_uuid);
        passed &= require(broken_meta_scan.has_issues() && read(copied_meta) == "{broken metadata",
            "Corrupt Scene metadata must be reported without regenerating its UUID");
    } catch (const std::exception& e) {
        std::cerr << "FAILED: " << e.what() << '\n'; passed = false;
    }
    std::error_code ec; std::filesystem::remove_all(root, ec);
    std::cout << (passed ? "BuildSettings tests passed\n" : "BuildSettings tests failed\n");
    return passed ? 0 : 1;
}
