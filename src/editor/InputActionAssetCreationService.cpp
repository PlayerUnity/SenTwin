#include "InputActionAssetCreationService.h"

#include "../assets/AssetUuid.h"

namespace sentwin::editor {

InputActionAssetCreationResult
InputActionAssetCreationService::create_default(
    const sentwin::core::ProjectContext& project,
    const std::filesystem::path& path,
    ProjectAssetEventQueue& events,
    std::string asset_uuid,
    sentwin::assets::InputActionAssetSaveOptions options) {
    if (asset_uuid.empty()) asset_uuid = generate_asset_uuid();
    auto asset = sentwin::assets::make_default_input_action_asset(asset_uuid);
    auto status = sentwin::assets::InputActionAssetSerializer::save(
        project, asset, path, std::move(options));
    if (!status.success()) return {std::move(status), path, std::move(asset_uuid)};
    if (!events.submit({ProjectAssetEventType::Created, path, {}, asset_uuid}))
        status = sentwin::assets::InputActionAssetResult::failed(
            sentwin::assets::InputActionAssetError::EventQueueFailed,
            "Input Action Asset was saved but its project event could not be queued",
            "Use Project Refresh to register the saved .input file");
    return {std::move(status), path, std::move(asset_uuid)};
}

} // namespace sentwin::editor
