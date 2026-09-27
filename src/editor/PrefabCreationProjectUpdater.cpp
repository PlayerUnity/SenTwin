#include "PrefabCreationProjectUpdater.h"

#include "ProjectDirectoryCache.h"
#include "../assets/AssetManager.h"

namespace nexus::editor {

nexus::assets::PrefabCreationResult
PrefabCreationProjectUpdater::enqueue_created(
    nexus::assets::PrefabCreationResult result,
    ProjectAssetEventQueue& queue) {
    if (!result.success()) return result;
    if (!queue.submit({ProjectAssetEventType::Created, result.final_path, {},
            result.prefab_asset_uuid.uuid})) {
        result.status = nexus::assets::PrefabCreationStatus::PartialSuccess;
        result.user_error = "Prefab 已保存，但无法提交项目资产更新事件。";
        result.diagnostic = "Use Project Refresh/Rebuild Registry to register the saved Prefab";
        return result;
    }
    result.status = nexus::assets::PrefabCreationStatus::RegistryPending;
    return result;
}

nexus::assets::PrefabCreationResult
PrefabCreationProjectUpdater::commit_created(
    nexus::assets::PrefabCreationResult result,
    const ProjectAssetEvent& event,
    AssetManager* asset_manager,
    ProjectDirectoryCache& directory_cache) {
    if (!result.file_saved() || event.type != ProjectAssetEventType::Created ||
        event.path.lexically_normal() != result.final_path.lexically_normal())
        return result;

    directory_cache.insert(event.path);
    directory_cache.notify_content_changed(event.path.parent_path());

    std::string error;
    bool registered = asset_manager &&
        asset_manager->apply_project_asset_created_or_modified(event.path, &error);
    if (registered) {
        const auto* entry = asset_manager->asset_registry().find_by_uuid(
            result.prefab_asset_uuid.uuid);
        const auto registered_path = entry
            ? (asset_manager->project_context().assets_root / entry->relative_path).
                lexically_normal()
            : std::filesystem::path{};
        registered = entry && entry->type == nexus::assets::AssetType::Prefab &&
            registered_path == result.final_path.lexically_normal();
        if (!registered) error = "Registry did not retain the Prefab UUID/path identity";
    }
    if (!registered) {
        result.status = nexus::assets::PrefabCreationStatus::RegistryCommitFailed;
        result.user_error = "Prefab 已保存，但资产注册失败；请执行 Refresh/Rebuild Registry。";
        result.diagnostic = error.empty() ? "AssetManager is unavailable" : std::move(error);
        return result;
    }
    result.status = nexus::assets::PrefabCreationStatus::Success;
    result.user_error.clear();
    result.diagnostic.clear();
    return result;
}

} // namespace nexus::editor
