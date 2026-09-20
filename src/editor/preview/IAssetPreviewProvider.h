#pragma once

#include "AssetPreviewTypes.h"

#include <string_view>

namespace nexus::editor::preview {

class IAssetPreviewProvider {
public:
    virtual ~IAssetPreviewProvider() = default;

    virtual AssetPreviewType preview_type() const noexcept = 0;
    virtual std::string_view provider_name() const noexcept = 0;
    virtual AssetPreviewCpuResult prepare_cpu(
        const AssetPreviewRequest& request) = 0;
};

} // namespace nexus::editor::preview
