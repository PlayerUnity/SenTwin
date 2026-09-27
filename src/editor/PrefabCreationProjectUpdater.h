#pragma once

#include "../assets/prefab/PrefabCreationService.h"
#include "ProjectAssetEventQueue.h"

class AssetManager;
class ProjectDirectoryCache;

namespace nexus::editor {

class PrefabCreationProjectUpdater {
public:
    static nexus::assets::PrefabCreationResult enqueue_created(
        nexus::assets::PrefabCreationResult result,
        ProjectAssetEventQueue& queue);

    static nexus::assets::PrefabCreationResult commit_created(
        nexus::assets::PrefabCreationResult result,
        const ProjectAssetEvent& event,
        AssetManager* asset_manager,
        ProjectDirectoryCache& directory_cache);
};

} // namespace nexus::editor
