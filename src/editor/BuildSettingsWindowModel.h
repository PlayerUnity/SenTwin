#pragma once

#include "../core/BuildSettingsService.h"
#include "../assets/registry/AssetRegistry.h"
#include <utility>

namespace sentwin::editor {

struct BuildSceneRow {
    std::string name;
    std::string path;
    bool missing = false;
};

// Value-only project window state. No Scene, Registry or directory-entry pointers.
// Each accepted edit is saved atomically before replacing the in-memory value.
class BuildSettingsWindowModel {
public:
    core::BuildSettingsResult open(const core::ProjectContext& project,
        const assets::AssetRegistry& registry);
    void project_closed();
    void invalidate_assets() { if (loaded_) refresh_required_ = true; }
    void refresh(const assets::AssetRegistry& registry);
    core::BuildSettingsResult add_scene(const std::string& uuid);
    core::BuildSettingsResult add_open_scene(const std::filesystem::path& saved_path,
        const assets::AssetRegistry& registry);
    core::BuildSettingsResult remove_scene(std::size_t index);
    core::BuildSettingsResult set_enabled(std::size_t index, bool enabled);
    core::BuildSettingsResult move_scene(std::size_t from, std::size_t to);
    core::BuildSettingsResult set_startup(std::size_t index);
    bool loaded() const { return loaded_; }
    bool refresh_required() const { return refresh_required_; }
    const core::BuildSettings& settings() const { return settings_; }
    const std::vector<BuildSceneRow>& rows() const { return rows_; }
    const std::vector<core::BuildSceneEntry>& available_scenes() const { return available_; }
    const core::BuildSettingsResult& last_result() const { return last_result_; }
    void set_error(core::BuildSettingsResult result) { last_result_ = std::move(result); }
private:
    core::BuildSettingsResult commit(core::BuildSettings candidate);
    core::BuildSettingsResult invalid_index();
    void rebuild_rows();
    static void repair_startup(core::BuildSettings& settings);
    core::ProjectContext project_;
    core::BuildSettings settings_;
    std::vector<BuildSceneRow> rows_;
    std::vector<core::BuildSceneEntry> available_;
    core::BuildSettingsResult last_result_;
    bool loaded_ = false;
    bool refresh_required_ = false;
};
} // namespace sentwin::editor
