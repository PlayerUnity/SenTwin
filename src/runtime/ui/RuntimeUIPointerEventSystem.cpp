#include "RuntimeUIPointerEventSystem.h"

#include <algorithm>

namespace nexus::runtime::ui {
namespace {

bool valid_target(GameObjectId id, std::span<const UIDrawCommand> commands) {
    return id.valid() && std::ranges::any_of(commands, [&](const auto& command) {
        return command.game_object_id == id && command.active &&
            command.raycast_target && command.color.a > 0.0f;
    });
}

} // namespace

UIPointerFrameResult RuntimeUIPointerEventSystem::evaluate(
    const UIPointerScope& scope,
    std::span<const UIDrawCommand> draw_commands,
    UiVec2 game_view_size,
    const nexus::input::RoutedInputFrame& frame) {
    UIPointerFrameResult result;
    if (!has_scope_ || scope_ != scope) {
        reset();
        scope_ = scope;
        has_scope_ = true;
    }
    if (scope.play_session_generation == 0 ||
        scope.input_generation != frame.input_generation ||
        scope.play_session_generation != frame.play_session_generation ||
        !frame.runtime_allowed || !frame.ui_pointer_allowed ||
        !valid_viewport(game_view_size)) {
        // Focus loss, Pause, Stop, invalid viewport and scope changes cancel
        // the press. There is no callback to a now-invalid target.
        reset();
        return result;
    }
    if (last_frame_sequence_ == frame.source_frame_sequence)
        return result;
    last_frame_sequence_ = frame.source_frame_sequence;

    const auto mouse = frame.runtime.mouse_game_view_position();
    const UiVec2 pixel{mouse.x, mouse.y};
    const auto hit = UIHitTester::hit_test(draw_commands, pixel, game_view_size);
    auto emit = [&](UIPointerEventType type, const GameObjectId& target) {
        result.events.push_back({type, target, pixel, frame.source_frame_sequence});
    };
    if (hovered_ != hit) {
        if (valid_target(hovered_, draw_commands))
            emit(UIPointerEventType::PointerExit, hovered_);
        hovered_ = hit;
        if (hovered_.valid())
            emit(UIPointerEventType::PointerEnter, hovered_);
    }
    if (owns_left_button_ && (!valid_target(pressed_, draw_commands) || hit != pressed_))
        click_eligible_ = false;

    const auto phase = frame.runtime.mouse_button_phase(
        nexus::input::NexusMouseButton::Left);
    if (phase == nexus::input::InputButtonPhase::Pressed && hit.valid()) {
        pressed_ = hit;
        owns_left_button_ = true;
        click_eligible_ = true;
        emit(UIPointerEventType::PointerDown, pressed_);
    }
    result.consume_left_button = owns_left_button_;
    if (phase == nexus::input::InputButtonPhase::Released && owns_left_button_) {
        if (valid_target(pressed_, draw_commands)) {
            emit(UIPointerEventType::PointerUp, pressed_);
            if (click_eligible_ && hit == pressed_)
                emit(UIPointerEventType::Click, pressed_);
        }
        pressed_ = {};
        owns_left_button_ = false;
        click_eligible_ = false;
    }
    return result;
}

void RuntimeUIPointerEventSystem::reset() noexcept {
    scope_ = {};
    hovered_ = {};
    pressed_ = {};
    last_frame_sequence_ = 0;
    has_scope_ = false;
    owns_left_button_ = false;
    click_eligible_ = false;
}

} // namespace nexus::runtime::ui
