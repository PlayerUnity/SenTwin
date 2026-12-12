#pragma once
#include "preview/AssetPreviewTypes.h"
#include <functional>
#include <optional>

enum class AssetCellBadge { None, Loading, Missing, Failed };

inline AssetCellBadge asset_cell_preview_badge(
    const sentwin::editor::preview::AssetPreviewQueryResult& preview) {
    using sentwin::editor::preview::AssetPreviewErrorType;
    using sentwin::editor::preview::AssetPreviewState;
    if (preview.error.type == AssetPreviewErrorType::AssetMissing ||
        preview.error.type == AssetPreviewErrorType::ArtifactMissing)
        return AssetCellBadge::Missing;
    switch (preview.state) {
    case AssetPreviewState::Queued:
    case AssetPreviewState::Preparing:
    case AssetPreviewState::ReadyForGpu:
    case AssetPreviewState::Rendering:
    case AssetPreviewState::Waiting:
        return AssetCellBadge::Loading;
    case AssetPreviewState::Failed:
        return AssetCellBadge::Failed;
    default:
        return AssetCellBadge::None;
    }
}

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
