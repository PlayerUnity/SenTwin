#include "InputSystem.h"

namespace sentwin::input {

void InputSystem::begin_input_frame() {
    if (frame_open_) return;
    backend_.begin_frame();
    frame_open_ = true;
}

void InputSystem::poll_platform_input() {
    if (frame_open_) backend_.poll_platform_input();
}

void InputSystem::publish_device_snapshot() {
    if (frame_open_) snapshot_ = backend_.snapshot();
}

void InputSystem::evaluate_actions(InputRoutingContext context) {
    actions_.evaluate(router_.route(context, snapshot_));
}

void InputSystem::end_input_frame() {
    if (!frame_open_) return;
    backend_.end_frame();
    frame_open_ = false;
}

const RoutedInputFrame& InputSystem::evaluate_player_actions(PlayerInputRoutingContext context) {
    const auto& routed = route_player_input(context);
    if (!context.paused || context.stepping) actions_.evaluate(routed.runtime);
    return routed;
}

const RoutedInputFrame& InputSystem::route_player_input(PlayerInputRoutingContext context) {
    if (!snapshot_.window_focused() || !context.viewport_size_valid || !context.runtime_active)
        release_runtime_capture();
    context.cursor_locked = backend_.cursor_locked();
    const auto& routed = router_.route_player_frame(snapshot_, context);
    // Paused host frames continue polling, but never advance Action state.
    return routed;
}

void InputSystem::release_runtime_capture() {
    backend_.set_cursor_locked(false);
    backend_.set_editor_mouse_capture(false);
}

void InputSystem::reset() {
    backend_.reset();
    snapshot_.reset();
    router_.reset();
    actions_.reset();
    frame_open_ = false;
}

} // namespace sentwin::input
