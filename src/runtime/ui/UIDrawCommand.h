#pragma once

#include "UIRuntimeLayoutSystem.h"

#include <cstdint>
#include <span>
#include <vector>

namespace nexus::runtime::ui {

// A visual producer supplies colors explicitly. UIRect is layout-only and an
// empty UI GameObject must not become a visible quad by accident.
struct UiSolidRectVisual {
    GameObjectId game_object_id;
    UiColor color{};
    std::int32_t control_order = 0;
    AssetHandle texture_ref;
    bool maintain_aspect = true;
    bool raycast_target = true;
    bool active = true;
};

struct UIDrawCommand {
    GameObjectId game_object_id;
    GameObjectId canvas_id;
    UiCalculatedRect screen_rect{};
    UiCalculatedRect clip_rect{};
    UiColor color{};
    std::int32_t canvas_sort_order = 0;
    std::uint64_t paint_order = 0;
    std::int32_t control_order = 0;
    AssetHandle texture_ref;
    bool maintain_aspect = true;
    bool raycast_target = true;
    bool active = true;
    UiTransform2D transform{};
    std::vector<UiVec2> clip_polygon;
};

std::vector<UIDrawCommand> build_ui_draw_commands(
    std::span<const UiLayoutEntry> layout,
    std::span<const UiSolidRectVisual> visuals);

} // namespace nexus::runtime::ui
