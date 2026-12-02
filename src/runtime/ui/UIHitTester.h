#pragma once

#include "UIDrawCommand.h"
#include "../../input/InputRouter.h"

#include <cstdint>
#include <span>

namespace sentwin::runtime::ui {

// Pure value-based hit testing. Draw commands already carry the effective
// Canvas/ancestor Active state, final pixel rect, clip, and paint order.
class UIHitTester {
public:
    [[nodiscard]] static GameObjectId hit_test(
        std::span<const UIDrawCommand> draw_commands,
        UiVec2 game_view_pixel, UiVec2 game_view_size) noexcept;

    // This stage only identifies a press target; it does not dispatch events.
    // The caller supplies the current InputRouter identity so an old frame
    // cannot produce a hit after Stop, Scene switch, or Project switch.
    [[nodiscard]] static GameObjectId hit_test_press(
        std::span<const UIDrawCommand> draw_commands,
        UiVec2 game_view_size,
        const sentwin::input::RoutedInputFrame& routed,
        std::uint64_t current_input_generation,
        std::uint64_t current_play_session_generation) noexcept;
};

} // namespace sentwin::runtime::ui
