#pragma once

#include "InputActionAssetSerializer.h"
#include "../registry/AssetRegistry.h"
#include "../../input/InputActionRuntime.h"

#include <cstdint>
#include <mutex>
#include <optional>
#include <unordered_map>

namespace nexus::assets {

struct InputActionAssetLoadRequest {
    std::string project_uuid;
    std::string asset_uuid;
    std::filesystem::path relative_path;
    std::uint64_t request_generation = 0;
    std::uint64_t project_generation = 0;
};

struct InputActionAssetLoadResult {
    InputActionAssetResult status;
    InputActionAssetLoadRequest request;
    std::optional<nexus::input::InputActionAsset> asset;
};

class InputActionAssetLoadService {
public:
    explicit InputActionAssetLoadService(nexus::core::ProjectContext project);

    std::optional<InputActionAssetLoadRequest> begin_load(
        std::string_view asset_uuid,
        const AssetRegistry& registry,
        InputActionAssetResult* error = nullptr);
    InputActionAssetLoadResult load(
        const InputActionAssetLoadRequest& request) const;
    InputActionAssetResult publish(
        InputActionAssetLoadResult result,
        nexus::input::InputActionRuntime& runtime);
    void invalidate_asset(std::string_view asset_uuid) noexcept;
    void invalidate_project() noexcept;
    [[nodiscard]] std::uint64_t current_generation(
        std::string_view asset_uuid) const noexcept;

private:
    bool current_locked(const InputActionAssetLoadRequest& request) const noexcept;

    nexus::core::ProjectContext project_;
    mutable std::mutex mutex_;
    std::unordered_map<std::string, std::uint64_t> generations_;
    std::uint64_t project_generation_ = 1;
};

} // namespace nexus::assets
