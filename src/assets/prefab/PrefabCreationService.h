#pragma once

#include "../../scene/PrefabDataBuilder.h"

#include <filesystem>
#include <optional>

class Scene;
namespace sentwin::core { struct ProjectContext; }

namespace sentwin::assets {

enum class PrefabCreationStatus : std::uint8_t {
    Success,
    RegistryPending,
    PartialSuccess,
    RegistryCommitFailed,
    InvalidProject,
    InvalidTarget,
    OutsideAssetsRoot,
    InstallationRootRejected,
    InvalidExtension,
    AssetUuidConflict,
    BuildFailed,
    DirectoryNotWritable,
    SerializationFailed,
    TemporaryWriteFailed,
    VerificationFailed,
    PublishFailed,
};

struct PrefabCreationResult {
    PrefabCreationStatus status = PrefabCreationStatus::InvalidTarget;
    AssetHandle prefab_asset_uuid;
    std::filesystem::path final_path;
    std::optional<sentwin::scene::PrefabData> prefab_data;
    std::unordered_map<GameObjectId, sentwin::scene::PrefabNodeId>
        game_object_to_prefab_node;
    std::string user_error;
    std::string diagnostic;

    bool success() const noexcept {
        return status == PrefabCreationStatus::Success && prefab_data.has_value();
    }
    bool file_saved() const noexcept {
        return prefab_data.has_value() && !final_path.empty() &&
            (status == PrefabCreationStatus::Success ||
             status == PrefabCreationStatus::RegistryPending ||
             status == PrefabCreationStatus::PartialSuccess ||
             status == PrefabCreationStatus::RegistryCommitFailed);
    }
};

class PrefabCreationService {
public:
    static PrefabCreationResult create(
        const sentwin::core::ProjectContext& project,
        const Scene& scene,
        const GameObjectId& root_id,
        const std::filesystem::path& target_path,
        std::optional<AssetHandle> prefab_asset_uuid = std::nullopt);
};

} // namespace sentwin::assets
