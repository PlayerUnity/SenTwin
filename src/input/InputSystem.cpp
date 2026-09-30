#include "InputSystem.h"

namespace nexus::input {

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

void InputSystem::reset() {
    backend_.reset();
    snapshot_.reset();
    router_.reset();
    actions_.reset();
    frame_open_ = false;
}

} // namespace nexus::input
