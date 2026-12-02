#pragma once
#include "AssetPreviewTypes.h"
#include <algorithm>
#include <cmath>
#include <optional>

namespace sentwin::editor::preview {
// Separate Inspector camera/display settings from Project's static generation 1,
// including when both consumers happen to request the same size class.
inline constexpr uint64_t InspectorPreviewSettingsGeneration = 2;
// UI-only policy: no Scene, GPU or provider ownership.
inline uint32_t inspector_preview_size(float width,float height,bool visible=true,bool expanded=true) noexcept {
    if(!visible || !expanded || !std::isfinite(width) || !std::isfinite(height))return 0;
    const float extent=std::min(width,height);
    return extent>=512?512u:extent>=256?256u:extent>=128?128u:0u;
}
class InspectorPreviewBinding {
    std::optional<AssetPreviewKey> key_;
public:
    void select(const AssetPreviewKey& key){key_=key;}
    void clear(){key_.reset();}
    const std::optional<AssetPreviewKey>& key()const noexcept{return key_;}
    bool accepts(const AssetPreviewKey& key)const noexcept{return key_ && *key_==key;}
};
}
