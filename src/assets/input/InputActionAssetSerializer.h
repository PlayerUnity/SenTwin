#pragma once

#include "../../input/InputActionDefinition.h"
#include "../../core/ProjectContext.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

namespace sentwin::assets {

enum class InputActionAssetError : std::uint8_t {
    None,
    InvalidProject,
    OutsideAssetsRoot,
    InstallationRootRejected,
    InvalidExtension,
    IoError,
    InvalidUtf8,
    InvalidDocument,
    UnsupportedVersion,
    DuplicateUuid,
    ValidationFailed,
    ProjectMismatch,
    AssetUuidConflict,
    AtomicPublishFailed,
    RegistryMissing,
    AsyncResultExpired,
    EventQueueFailed
};

struct InputActionAssetResult {
    InputActionAssetError error = InputActionAssetError::None;
    std::string message;
    std::string diagnostic;

    [[nodiscard]] bool success() const noexcept {
        return error == InputActionAssetError::None;
    }
    static InputActionAssetResult ok() { return {}; }
    static InputActionAssetResult failed(
        InputActionAssetError code, std::string message, std::string diagnostic = {}) {
        return {code, std::move(message), std::move(diagnostic)};
    }
};

struct InputActionAssetSaveOptions {
    std::filesystem::path editor_installation_root;
};

class InputActionAssetSerializer {
public:
    static constexpr std::uint32_t kFormatVersion = 1;
    static constexpr const char* kFileExtension = ".input";
    static constexpr const char* kLegacyFileExtension = ".ninput";

    static InputActionAssetResult save(
        const sentwin::core::ProjectContext& project,
        const sentwin::input::InputActionAsset& asset,
        const std::filesystem::path& path,
        InputActionAssetSaveOptions options = {});
    static InputActionAssetResult load(
        const sentwin::core::ProjectContext& project,
        const std::filesystem::path& path,
        sentwin::input::InputActionAsset& asset);
    static InputActionAssetResult serialize_to_utf8(
        const sentwin::core::ProjectContext& project,
        const sentwin::input::InputActionAsset& asset,
        std::string& bytes);
    static InputActionAssetResult deserialize_from_utf8(
        const sentwin::core::ProjectContext& project,
        std::string_view bytes,
        sentwin::input::InputActionAsset& asset);
};

// Pure factory. It is called only by an explicit user creation operation.
sentwin::input::InputActionAsset make_default_input_action_asset(
    std::string asset_uuid);

} // namespace sentwin::assets
