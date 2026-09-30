#pragma once

#include "ProjectAssetEventQueue.h"
#include "../assets/input/InputActionAssetSerializer.h"

namespace nexus::editor {

struct InputActionAssetCreationResult {
    nexus::assets::InputActionAssetResult status;
    std::filesystem::path path;
    std::string asset_uuid;
};

class InputActionAssetCreationService {
public:
    // Explicit user operation. Merely opening a Project never calls this.
    static InputActionAssetCreationResult create_default(
        const nexus::core::ProjectContext& project,
        const std::filesystem::path& path,
        ProjectAssetEventQueue& events,
        std::string asset_uuid = {},
        nexus::assets::InputActionAssetSaveOptions options = {});
};

} // namespace nexus::editor
