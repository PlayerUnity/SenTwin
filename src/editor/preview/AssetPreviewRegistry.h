#pragma once

#include "IAssetPreviewProvider.h"

#include <map>
#include <memory>

namespace sentwin::editor::preview {

enum class AssetPreviewRegistrationResult : std::uint8_t {
    Registered,
    Replaced,
    InvalidProvider,
};

class AssetPreviewRegistry {
public:
    explicit AssetPreviewRegistry(
        std::shared_ptr<IAssetPreviewProvider> default_provider = {});

    AssetPreviewRegistrationResult register_provider(
        assets::AssetType asset_type,
        std::shared_ptr<IAssetPreviewProvider> provider,
        bool replace = false);
    std::shared_ptr<IAssetPreviewProvider> provider_for(
        assets::AssetType asset_type) const noexcept;
    std::shared_ptr<IAssetPreviewProvider> default_provider() const noexcept {
        return default_provider_;
    }
    std::size_t registered_count() const noexcept {
        return providers_.size();
    }
    bool has_provider(assets::AssetType type) const noexcept {
        return providers_.contains(type);
    }

private:
    std::shared_ptr<IAssetPreviewProvider> default_provider_;
    std::map<assets::AssetType, std::shared_ptr<IAssetPreviewProvider>>
        providers_;
};

} // namespace sentwin::editor::preview
