#pragma once
#include "preview/AssetPreviewTypes.h"
#include <functional>
#include <optional>

// Match the renderer's finite size classes using physical (DPI-scaled) pixels.
inline std::uint32_t asset_cell_preview_extent(double pixels) {
    if (!std::isfinite(pixels) || pixels <= 64) return 64;
    if (pixels <= 128) return 128;
    if (pixels <= 256) return 256;
    return 512;
}
template<class Query>
std::optional<sentwin::editor::preview::AssetPreviewQueryResult> query_visible_asset_cell_preview(
    bool visible, std::optional<sentwin::editor::preview::AssetPreviewRequest> request, Query&& query) {
    if (!visible || !request || !request->valid()) return {};
    request->priority = sentwin::editor::preview::AssetPreviewPriority::ProjectVisible;
    request->realtime = false;
    return query(std::move(*request));
}
