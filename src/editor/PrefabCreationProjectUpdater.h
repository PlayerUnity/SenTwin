#pragma once

#include "../assets/prefab/PrefabCreationService.h"
#include "ProjectAssetEventQueue.h"

class AssetManager;
class ProjectDirectoryCache;

namespace sentwin::editor {

class PrefabCreationProjectUpdater {
public:
    static sentwin::assets::PrefabCreationResult enqueue_created(
        sentwin::assets::PrefabCreationResult result,
        ProjectAssetEventQueue& queue);

    static sentwin::assets::PrefabCreationResult commit_created(
        sentwin::assets::PrefabCreationResult result,
        const ProjectAssetEvent& event,
        AssetManager* asset_manager,
        ProjectDirectoryCache& directory_cache);
};

} // namespace sentwin::editor
