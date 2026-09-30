#include "InputActionAssetCreationService.h"

#include "../assets/AssetUuid.h"

namespace nexus::editor {

InputActionAssetCreationResult
InputActionAssetCreationService::create_default(
    const nexus::core::ProjectContext& project,
    const std::filesystem::path& path,
    ProjectAssetEventQueue& events,
    std::string asset_uuid,
    nexus::assets::InputActionAssetSaveOptions options) {
    if (asset_uuid.empty()) asset_uuid = generate_asset_uuid();
    auto asset = nexus::assets::make_default_input_action_asset(asset_uuid);
    auto status = nexus::assets::InputActionAssetSerializer::save(
        project, asset, path, std::move(options));
    if (!status.success()) return {std::move(status), path, std::move(asset_uuid)};
    if (!events.submit({ProjectAssetEventType::Created, path, {}, asset_uuid}))
        status = nexus::assets::InputActionAssetResult::failed(
            nexus::assets::InputActionAssetError::EventQueueFailed,
            "Input Action Asset was saved but its project event could not be queued",
            "Use Project Refresh to register the saved .ninput file");
    return {std::move(status), path, std::move(asset_uuid)};
}

} // namespace nexus::editor
