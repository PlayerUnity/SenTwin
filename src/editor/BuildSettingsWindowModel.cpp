#include "BuildSettingsWindowModel.h"
#include "../core/Utf8Path.h"

#include <algorithm>

namespace sentwin::editor {
using namespace core;

BuildSettingsResult BuildSettingsWindowModel::open(const ProjectContext& project,
    const assets::AssetRegistry& registry) {
    project_closed();
    project_ = project;
    auto loaded = BuildSettingsService::load(project);
    if (loaded.result.error == BuildSettingsError::MissingFile) {
        settings_ = BuildSettingsService::defaults(project);
        last_result_ = BuildSettingsService::validate(project, settings_);
        loaded_ = last_result_.success();
    } else {
        last_result_ = loaded.result;
        loaded_ = loaded.settings.has_value();
        if (loaded_) settings_ = std::move(*loaded.settings);
    }
    if (loaded_) refresh(registry);
    return last_result_;
}

void BuildSettingsWindowModel::project_closed() {
    project_ = {};
    settings_ = {};
    rows_.clear();
    available_.clear();
    last_result_ = {};
    loaded_ = refresh_required_ = false;
}

void BuildSettingsWindowModel::refresh(const assets::AssetRegistry& registry) {
    refresh_required_ = false;
    if (!loaded_) return;
    // UUID resolution refreshes diagnostics only; it never mutates the Scene.
    std::vector<BuildSettingsResult> issues;
    const auto result = BuildSettingsService::resolve_scene_paths(project_, settings_, registry, &issues);
    available_.clear();
    for (const auto& entry : registry.entries()) {
        if (entry.type != assets::AssetType::Scene || entry.missing) continue;
        std::error_code error;
        const auto absolute = project_.assets_root / entry.relative_path;
        if (!std::filesystem::is_regular_file(absolute, error) || error) continue;
        BuildSceneEntry candidate{entry.handle.uuid,
            absolute.lexically_normal().lexically_relative(project_.project_root.lexically_normal()), true};
        auto probe = BuildSettingsService::defaults(project_);
        probe.scenes = {candidate};
        probe.startup_scene_uuid = candidate.asset_uuid;
        if (BuildSettingsService::validate(project_, probe).success())
            available_.push_back(std::move(candidate));
    }
    std::sort(available_.begin(), available_.end(), [](const auto& a, const auto& b) {
        return a.relative_path.generic_u8string() < b.relative_path.generic_u8string();
    });
    rebuild_rows();
    if (!result.success()) last_result_ = result;
    else if (last_result_.error == BuildSettingsError::SceneMissing ||
             last_result_.error == BuildSettingsError::SceneTypeMismatch) last_result_ = {};
}

void BuildSettingsWindowModel::rebuild_rows() {
    rows_.clear();
    for (const auto& scene : settings_.scenes) {
        const bool exists = std::any_of(available_.begin(), available_.end(),
            [&](const auto& entry) { return entry.asset_uuid == scene.asset_uuid; });
        rows_.push_back({path_to_utf8(scene.relative_path.stem()),
            path_to_utf8(scene.relative_path), !exists});
    }
}

void BuildSettingsWindowModel::repair_startup(BuildSettings& settings) {
    const auto current = std::find_if(settings.scenes.begin(), settings.scenes.end(),
        [&](const auto& scene) { return scene.enabled && scene.asset_uuid == settings.startup_scene_uuid; });
    if (current != settings.scenes.end()) return;
    const auto first = std::find_if(settings.scenes.begin(), settings.scenes.end(),
        [](const auto& scene) { return scene.enabled; });
    settings.startup_scene_uuid = first == settings.scenes.end() ? std::string{} : first->asset_uuid;
}

BuildSettingsResult BuildSettingsWindowModel::commit(BuildSettings candidate) {
    if (!loaded_) return last_result_ = {BuildSettingsError::InvalidData, "BuildSettings is not editable; reload or repair the original file."};
    repair_startup(candidate);
    last_result_ = BuildSettingsService::save(project_, candidate);
    if (last_result_.success()) {
        settings_ = std::move(candidate);
        rebuild_rows();
    }
    return last_result_;
}

BuildSettingsResult BuildSettingsWindowModel::invalid_index() {
    return last_result_ = {BuildSettingsError::InvalidData, "Invalid BuildSettings Scene row."};
}
BuildSettingsResult BuildSettingsWindowModel::add_scene(const std::string& uuid) {
    const auto existing = std::find_if(settings_.scenes.begin(), settings_.scenes.end(),
        [&](const auto& entry) { return entry.asset_uuid == uuid; });
    if (existing != settings_.scenes.end())
        return last_result_ = {BuildSettingsError::DuplicateSceneUuid, "Scene is already in BuildSettings.", {}, uuid};
    const auto source = std::find_if(available_.begin(), available_.end(),
        [&](const auto& entry) { return entry.asset_uuid == uuid; });
    if (source == available_.end())
        return last_result_ = {BuildSettingsError::SceneMissing, "Select a saved Scene registered in the current project.", {}, uuid};
    auto candidate = settings_;
    candidate.scenes.push_back(*source);
    return commit(std::move(candidate));
}
BuildSettingsResult BuildSettingsWindowModel::add_open_scene(
    const std::filesystem::path& saved_path, const assets::AssetRegistry& registry) {
    if (saved_path.empty())
        return last_result_ = {BuildSettingsError::SceneMissing, "Save the Untitled Scene before adding it to BuildSettings."};
    const auto relative = saved_path.lexically_normal().lexically_relative(project_.assets_root.lexically_normal());
    const auto uuid = registry.uuid_for_relative_path(relative);
    if (!uuid)
        return last_result_ = {BuildSettingsError::SceneMissing, "Open Scene has no resource UUID in the current project."};
    refresh(registry);
    return add_scene(*uuid);
}
BuildSettingsResult BuildSettingsWindowModel::remove_scene(std::size_t index) {
    if (index >= settings_.scenes.size()) return invalid_index();
    auto candidate = settings_;
    candidate.scenes.erase(candidate.scenes.begin() + index);
    return commit(std::move(candidate));
}
BuildSettingsResult BuildSettingsWindowModel::set_enabled(std::size_t index, bool enabled) {
    if (index >= settings_.scenes.size()) return invalid_index();
    auto candidate = settings_;
    candidate.scenes[index].enabled = enabled;
    return commit(std::move(candidate));
}
BuildSettingsResult BuildSettingsWindowModel::move_scene(std::size_t from, std::size_t to) {
    if (from >= settings_.scenes.size() || to >= settings_.scenes.size()) return invalid_index();
    auto candidate = settings_;
    auto entry = candidate.scenes[from];
    candidate.scenes.erase(candidate.scenes.begin() + from);
    candidate.scenes.insert(candidate.scenes.begin() + to, std::move(entry));
    return commit(std::move(candidate));
}
BuildSettingsResult BuildSettingsWindowModel::set_startup(std::size_t index) {
    if (index >= settings_.scenes.size()) return invalid_index();
    if (!settings_.scenes[index].enabled || rows_[index].missing)
        return last_result_ = {BuildSettingsError::InvalidStartupScene, "Startup Scene must be enabled and available."};
    auto candidate = settings_;
    candidate.startup_scene_uuid = candidate.scenes[index].asset_uuid;
    return commit(std::move(candidate));
}
} // namespace sentwin::editor
