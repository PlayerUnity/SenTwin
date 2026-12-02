#include "UIDrawCommand.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace sentwin::runtime::ui {

std::vector<UIDrawCommand> build_ui_draw_commands(
    std::span<const UiLayoutEntry> layout,
    std::span<const UiSolidRectVisual> visuals) {
    std::vector<std::size_t> indices(visuals.size());
    std::iota(indices.begin(), indices.end(), 0);
    std::stable_sort(indices.begin(), indices.end(), [&](auto a, auto b) {
        const auto& left = visuals[a];
        const auto& right = visuals[b];
        if (left.game_object_id != right.game_object_id)
            return left.game_object_id < right.game_object_id;
        return left.control_order < right.control_order;
    });
    std::vector<UIDrawCommand> commands;
    commands.reserve(visuals.size());
    for (const auto& entry : layout) {
        const auto first = std::lower_bound(indices.begin(), indices.end(),
            entry.game_object_id, [&](std::size_t i, const GameObjectId& id) {
                return visuals[i].game_object_id < id;
            });
        for (auto it = first; it != indices.end() &&
             visuals[*it].game_object_id == entry.game_object_id; ++it) {
            const auto& visual = visuals[*it];
            if (!std::isfinite(visual.color.r) || !std::isfinite(visual.color.g) ||
                !std::isfinite(visual.color.b) || !std::isfinite(visual.color.a) ||
                !std::isfinite(entry.screen_rect.min.x) ||
                !std::isfinite(entry.screen_rect.min.y) ||
                !std::isfinite(entry.screen_rect.size.x) ||
                !std::isfinite(entry.screen_rect.size.y) ||
                !std::isfinite(entry.clip_rect.min.x) ||
                !std::isfinite(entry.clip_rect.min.y) ||
                !std::isfinite(entry.clip_rect.size.x) ||
                !std::isfinite(entry.clip_rect.size.y) ||
                !visual.active || visual.color.a <= 0.0f ||
                entry.screen_rect.size.x <= 0.0f ||
                entry.screen_rect.size.y <= 0.0f ||
                entry.clip_rect.size.x <= 0.0f ||
                entry.clip_rect.size.y <= 0.0f)
                continue;
            commands.push_back({entry.game_object_id, entry.canvas_id,
                entry.screen_rect, entry.clip_rect, visual.color,
                entry.canvas_sort_order, entry.paint_order,
                visual.control_order, visual.texture_ref,
                visual.maintain_aspect, visual.raycast_target,
                visual.active});
            commands.back().transform=entry.transform;
            commands.back().clip_polygon=entry.clip_polygon;
        }
    }
    return commands;
}

} // namespace sentwin::runtime::ui
