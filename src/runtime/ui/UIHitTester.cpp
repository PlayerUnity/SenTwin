#include "UIHitTester.h"

#include <cmath>
#include <cstddef>
#include <tuple>

namespace sentwin::runtime::ui {
namespace {

bool contains(UiCalculatedRect rect, UiVec2 point) noexcept {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) &&
        std::isfinite(rect.size.x) && std::isfinite(rect.size.y) &&
        rect.size.x > 0.0f && rect.size.y > 0.0f &&
        point.x >= rect.min.x && point.y >= rect.min.y &&
        point.x < rect.min.x + rect.size.x &&
        point.y < rect.min.y + rect.size.y;
}

} // namespace

GameObjectId UIHitTester::hit_test(
    std::span<const UIDrawCommand> draw_commands,
    UiVec2 game_view_pixel, UiVec2 game_view_size) noexcept {
    if (!valid_viewport(game_view_size) ||
        !std::isfinite(game_view_pixel.x) ||
        !std::isfinite(game_view_pixel.y) ||
        game_view_pixel.x < 0.0f || game_view_pixel.y < 0.0f ||
        game_view_pixel.x >= game_view_size.x ||
        game_view_pixel.y >= game_view_size.y)
        return {};

    const UIDrawCommand* top = nullptr;
    std::size_t top_index = 0;
    for (std::size_t i = 0; i < draw_commands.size(); ++i) {
        const auto& command = draw_commands[i];
        if (!command.game_object_id.valid() || !command.active ||
            !command.raycast_target || command.color.a <= 0.0f ||
            !std::isfinite(command.color.a) ||
            !contains(command.screen_rect, command.transform.inverse(game_view_pixel)) ||
            (!command.clip_polygon.empty() && !ui_polygon_contains(command.clip_polygon, game_view_pixel)) ||
            !contains(command.clip_rect, game_view_pixel))
            continue;
        // Match RuntimeUIRenderPass's stable Canvas/paint/control sort.
        // Equal keys draw in input order, so the later item wins.
        if (!top || std::tie(command.canvas_sort_order, command.paint_order,
                command.control_order, i) >
                std::tie(top->canvas_sort_order, top->paint_order,
                    top->control_order, top_index)) {
            top = &command;
            top_index = i;
        }
    }
    return top ? top->game_object_id : GameObjectId{};
}

GameObjectId UIHitTester::hit_test_press(
    std::span<const UIDrawCommand> draw_commands,
    UiVec2 game_view_size,
    const sentwin::input::RoutedInputFrame& routed,
    std::uint64_t current_input_generation,
    std::uint64_t current_play_session_generation) noexcept {
    if (!routed.ui_pointer_allowed || !routed.runtime_allowed ||
        routed.input_generation != current_input_generation ||
        current_play_session_generation == 0 ||
        routed.play_session_generation != current_play_session_generation ||
        routed.runtime.mouse_button_phase(sentwin::input::SenTwinMouseButton::Left) !=
            sentwin::input::InputButtonPhase::Pressed)
        return {};
    const auto mouse = routed.runtime.mouse_game_view_position();
    return hit_test(draw_commands, {mouse.x, mouse.y}, game_view_size);
}

} // namespace sentwin::runtime::ui
