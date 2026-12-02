#include "editor/BuildSettingsWindowModel.h"
#include "core/Utf8Path.h"
#include "assets/AssetUuid.h"

#include <fstream>
#include <iostream>
#include <stdexcept>
#include <iterator>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace {
using namespace sentwin;
bool check(bool value, const char* message) {
    if (!value) std::cerr << "FAILED: " << message << '\n';
    return value;
}
void write(const std::filesystem::path& path, const std::string& bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary);
    stream << bytes;
    if (!stream) throw std::runtime_error("Cannot prepare test data");
}
std::string read(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), {}};
}
void add(assets::AssetRegistry& registry, const core::ProjectContext& project,
    const std::string& uuid, const std::filesystem::path& path) {
    write(project.assets_root / path, "scene bytes must remain unchanged");
    assets::AssetRegistryEntry entry;
    entry.type = assets::AssetType::Scene;
    entry.handle.uuid = uuid;
    entry.relative_path = path;
    if (registry.register_asset(entry) != assets::AssetRegistrationResult::Added)
        throw std::runtime_error("Cannot prepare registry");
}
}
int main() {
    using namespace sentwin;
    bool passed = true;
    const auto root = std::filesystem::temp_directory_path() /
        core::path_from_utf8("SenTwin 构建窗口 " + generate_asset_uuid());
    try {
        const auto project = core::ProjectContext::legacy_development(root / "A", "产品甲", "project-a");
        const auto second_project = core::ProjectContext::legacy_development(root / "B", "产品乙", "project-b");
        assets::AssetRegistry registry;
        add(registry, project, "scene-a", core::path_from_utf8("场景/入口.nscene"));
        add(registry, project, "scene-b", "Scenes/Level.scene");
        add(registry, project, "scene-c", "Scenes/Last.scene");
        editor::BuildSettingsWindowModel model;
        passed &= check(model.open(project, registry).success() && model.loaded() &&
            model.available_scenes().size() == 3 && model.settings().scenes.empty() &&
            !std::filesystem::exists(core::BuildSettingsService::settings_path(project)),
            "Opening a new window must not write default settings");
        passed &= check(model.add_open_scene({}, registry).error == core::BuildSettingsError::SceneMissing &&
            model.settings().scenes.empty() && !std::filesystem::exists(core::BuildSettingsService::settings_path(project)),
            "Untitled / cancelled Save As must not enter the list");
        passed &= check(model.add_open_scene(project.assets_root / core::path_from_utf8("场景/入口.nscene"), registry).success() &&
            model.settings().startup_scene_uuid == "scene-a" && model.rows()[0].name == "入口",
            "Saved open Scene should use UUID and become the initial startup");
        passed &= check(model.add_scene("scene-b").success() && model.add_scene("scene-c").success() &&
            model.add_scene("scene-b").error == core::BuildSettingsError::DuplicateSceneUuid &&
            model.settings().scenes.size() == 3, "Duplicate add must not append a second row");
        passed &= check(model.set_startup(1).success() && model.move_scene(2, 0).success() &&
            model.settings().scenes[0].asset_uuid == "scene-c" && model.settings().scenes[1].asset_uuid == "scene-a" &&
            model.settings().startup_scene_uuid == "scene-b", "Order changes must preserve startup UUID");
        passed &= check(core::BuildSettingsService::load(project).settings == model.settings(),
            "Window changes must persist independently of Scene commands");
        passed &= check(model.set_enabled(2, false).success() && model.settings().startup_scene_uuid == "scene-c" &&
            model.set_startup(2).error == core::BuildSettingsError::InvalidStartupScene,
            "Disabling startup selects first enabled Scene; disabled row cannot be startup");
        const auto source = project.assets_root / core::path_from_utf8("场景/入口.nscene");
        const auto moved = project.assets_root / core::path_from_utf8("场景/改名.nscene");
        std::filesystem::rename(source, moved);
        registry.apply_moved(core::path_from_utf8("场景/入口.nscene"), core::path_from_utf8("场景/改名.nscene"));
        model.invalidate_assets();
        passed &= check(model.refresh_required(), "Asset event must invalidate cached row state");
        model.refresh(registry);
        passed &= check(!model.refresh_required() && model.rows()[1].name == "改名" &&
            model.settings().scenes[1].asset_uuid == "scene-a" && !model.rows()[1].missing &&
            model.rows()[1].path == "assets/场景/改名.nscene", "Move/rename must update path by UUID");
        const auto bytes = read(moved);
        passed &= check(model.remove_scene(1).success() && std::filesystem::exists(moved) && read(moved) == bytes,
            "Removing a list row must not delete or change Scene bytes");
        std::filesystem::remove(project.assets_root / "Scenes/Last.scene");
        model.invalidate_assets();
        model.refresh(registry); // Even a stale registry entry cannot hide a deleted file.
        passed &= check(model.rows()[0].missing && model.settings().startup_scene_uuid == "scene-c" &&
            model.set_startup(0).error == core::BuildSettingsError::InvalidStartupScene,
            "Missing startup must be visible and cannot be silently replaced with a different asset");
        registry.apply_deleted("scene-c");
        model.refresh(registry);
        passed &= check(model.rows()[0].missing && model.remove_scene(0).success() &&
            model.settings().startup_scene_uuid.empty(), "Removing the last enabled Scene clears startup safely");
        passed &= check(model.set_enabled(0, true).success() && model.settings().startup_scene_uuid == "scene-b",
            "Enabling a row restores a valid startup");
#ifdef _WIN32
        const auto file = core::BuildSettingsService::settings_path(project);
        const auto old_bytes = read(file);
        const auto old_settings = model.settings();
        passed &= check(SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_READONLY) != 0, "Read-only fixture");
        const auto failed = model.set_enabled(0, false);
        SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_NORMAL);
        passed &= check(failed.error == core::BuildSettingsError::IoError && model.settings() == old_settings &&
            read(file) == old_bytes, "Failed save must roll back the in-memory list");
#endif
        model.project_closed();
        passed &= check(!model.loaded() && model.rows().empty() && model.available_scenes().empty() &&
            !model.refresh_required(), "Close Project must release all window state");
        assets::AssetRegistry other_registry;
        add(other_registry, second_project, "scene-b", "Other.scene");
        passed &= check(model.open(second_project, other_registry).success() && model.settings().scenes.empty() &&
            model.add_scene("scene-b").success() && model.rows()[0].path == "assets/Other.scene" &&
            model.settings().project_uuid == "project-b", "Project switch must not inherit rows or paths");
        passed &= check(core::BuildSettingsService::load(project).settings->scenes[0].relative_path == "assets/Scenes/Level.scene",
            "Other project window edits cannot write Project A");
        passed &= check(model.open(project, registry).success() && model.settings().scenes.size() == 1 &&
            model.move_scene(0, 99).error == core::BuildSettingsError::InvalidData,
            "Reopen must load committed rows and reject stale indices");
        write(core::BuildSettingsService::settings_path(project), "{broken");
        passed &= check(!model.open(project, registry).success() && !model.loaded() &&
            model.add_scene("scene-b").error != core::BuildSettingsError::None &&
            read(core::BuildSettingsService::settings_path(project)) == "{broken",
            "Damaged file must disable edits without overwriting its data");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n'; passed = false;
    }
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::cout << (passed ? "BuildSettings window tests passed\n" : "BuildSettings window tests failed\n");
    return passed ? 0 : 1;
}
