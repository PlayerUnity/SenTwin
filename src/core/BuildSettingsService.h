#pragma once

#include "BuildSettings.h"
#include "ProjectContext.h"

#include <optional>

namespace sentwin::assets { class AssetRegistry; }

namespace sentwin::core {

struct BuildSettingsLoadResult {
    BuildSettingsResult result;
    // Missing/damaged files never yield synthetic settings for automatic saving.
    // Registry resolution failures retain parsed data for explicit repair.
    std::optional<BuildSettings> settings;
    std::vector<BuildSettingsResult> scene_issues;
};

class BuildSettingsService {
public:
    static std::filesystem::path settings_path(const ProjectContext& project);
    static BuildSettings defaults(const ProjectContext& project);
    static BuildSettingsResult validate(const ProjectContext& project,
        const BuildSettings& settings);
    static BuildSettingsLoadResult load(const ProjectContext& project,
        const sentwin::assets::AssetRegistry* registry = nullptr);
    static BuildSettingsResult save(const ProjectContext& project,
        const BuildSettings& settings);
    // Refreshes diagnostic paths by UUID. Missing non-startup entries are retained
    // and reported as issues; a missing startup Scene is a structured failure.
    static BuildSettingsResult resolve_scene_paths(const ProjectContext& project,
        BuildSettings& settings, const sentwin::assets::AssetRegistry& registry,
        std::vector<BuildSettingsResult>* issues = nullptr);
};

} // namespace sentwin::core
