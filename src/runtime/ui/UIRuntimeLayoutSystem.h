#pragma once

#include "UIRectLayout.h"
#include "UIRotatedGeometry.h"
#include "../../scene/GameObjectId.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace nexus::runtime::ui {

// A value-only view of the existing GameObject hierarchy. Callers may discard
// the Scene immediately after capture; the layout system never retains it.
struct UiLayoutNodeSnapshot {
    GameObjectId id;
    GameObjectId parent_id;
    std::size_t sibling_index = 0;
    bool active = true;
    std::optional<UiCanvasData> canvas;
    std::optional<UiRectData> rect;
};

struct UiLayoutSceneSnapshot {
    std::string project_uuid;
    std::string scene_identity;
    std::uint64_t scene_generation = 0;
    std::vector<UiLayoutNodeSnapshot> nodes;
};

struct UiLayoutEntry {
    GameObjectId game_object_id;
    GameObjectId canvas_id;
    UiCalculatedRect screen_rect{}; // Pixel coordinates, origin at Game View top-left.
    UiCalculatedRect clip_rect{};   // Intersected with viewport and parent Rects.
    std::int32_t canvas_sort_order = 0;
    std::uint64_t paint_order = 0;
    std::uint64_t layout_generation = 0;
    UiTransform2D transform{};
    std::vector<UiVec2> clip_polygon;
};

enum class UiLayoutUpdateStatus : std::uint8_t {
    Ready, ZeroViewport, InvalidSnapshot
};

struct UiLayoutStatistics {
    std::size_t input_nodes = 0;
    std::size_t canvas_count = 0;
    std::size_t output_count = 0;
    std::size_t recalculated_nodes = 0;
    std::size_t reused_nodes = 0;
    std::size_t invalid_subtrees = 0;
    bool scope_rebuilt = false;
    bool viewport_rebuilt = false;
    bool hierarchy_changed = false;
};

struct UiLayoutUpdateResult {
    UiLayoutUpdateStatus status = UiLayoutUpdateStatus::InvalidSnapshot;
    std::uint64_t layout_generation = 0;
    UiLayoutStatistics statistics{};
};

class UIRuntimeLayoutSystem {
public:
    UiLayoutUpdateResult update(const UiLayoutSceneSnapshot& scene,
        UiVec2 game_view_pixels, float dpi_scale = 1.0f);
    void invalidate() noexcept;

    const std::vector<UiLayoutEntry>& entries() const noexcept { return entries_; }
    std::uint64_t layout_generation() const noexcept { return generation_; }

private:
    struct CachedNode {
        std::uint64_t source_fingerprint = 0;
        std::uint64_t parent_layout_generation = 0;
        UiLayoutEntry entry{};
    };
    std::unordered_map<GameObjectId, CachedNode> cache_;
    std::vector<UiLayoutEntry> entries_;
    std::string project_uuid_;
    std::string scene_identity_;
    std::uint64_t scene_generation_ = 0;
    std::uint64_t structure_fingerprint_ = 0;
    UiVec2 viewport_{};
    float dpi_scale_ = 0.0f;
    std::uint64_t generation_ = 0;
    std::uint64_t node_generation_ = 0;
    bool valid_viewport_ = false;
};

} // namespace nexus::runtime::ui
