#include "InputDeviceState.h"

namespace sentwin::input {

void InputDeviceState::begin_frame() {
    previous_keys_ = current_keys_;
    previous_mouse_ = current_mouse_;
    mouse_delta_ = {};
    scroll_delta_ = {};
    text_input_.clear();
    ++frame_sequence_;
    frame_open_ = true;
}

void InputDeviceState::reset() noexcept {
    current_keys_.fill(false);
    previous_keys_.fill(false);
    current_mouse_.fill(false);
    previous_mouse_.fill(false);
    mouse_window_position_ = {};
    mouse_game_view_position_ = {};
    mouse_delta_ = {};
    scroll_delta_ = {};
    text_input_.clear();
    window_focused_ = false;
    frame_open_ = false;
}

InputDeviceState InputDeviceState::neutralized_for_routing() const {
    InputDeviceState result = *this;
    result.current_keys_.fill(false);
    result.previous_keys_.fill(false);
    result.current_mouse_.fill(false);
    result.previous_mouse_.fill(false);
    result.mouse_delta_ = {};
    result.scroll_delta_ = {};
    result.text_input_.clear();
    return result;
}

InputDeviceState InputDeviceState::neutralized_keyboard() const {
    InputDeviceState result = *this;
    result.current_keys_.fill(false);
    result.previous_keys_.fill(false);
    result.text_input_.clear();
    return result;
}

InputDeviceState InputDeviceState::suppress_controls(const KeyState& keys, const MouseState& mouse, bool clear_transients) const {
    InputDeviceState result = *this;
    for (std::size_t i = 0; i < keys.size(); ++i) if (keys[i]) result.current_keys_[i] = result.previous_keys_[i] = false;
    for (std::size_t i = 0; i < mouse.size(); ++i) if (mouse[i]) result.current_mouse_[i] = result.previous_mouse_[i] = false;
    if (clear_transients) { result.mouse_delta_ = {}; result.scroll_delta_ = {}; result.text_input_.clear(); }
    return result;
}

InputDeviceState InputDeviceState::without_button_edges() const {
    InputDeviceState result = *this;
    result.previous_keys_ = result.current_keys_;
    result.previous_mouse_ = result.current_mouse_;
    return result;
}

InputDeviceState InputDeviceState::without_mouse_button(SenTwinMouseButton button) const {
    InputDeviceState result = *this;
    const auto index = static_cast<std::size_t>(button);
    if (index < result.current_mouse_.size()) {
        result.current_mouse_[index] = false;
        result.previous_mouse_[index] = false;
    }
    return result;
}

bool InputDeviceState::set_key(SenTwinKey key, bool down) noexcept {
    if (!valid_key(key)) return false;
    current_keys_[static_cast<std::size_t>(key)] = down;
    return true;
}

bool InputDeviceState::set_mouse_button(SenTwinMouseButton button, bool down) noexcept {
    const auto index = static_cast<std::size_t>(button);
    if (index >= current_mouse_.size()) return false;
    current_mouse_[index] = down;
    return true;
}

void InputDeviceState::set_mouse_window_position(InputVector2 value) noexcept {
    mouse_window_position_ = value;
}

void InputDeviceState::set_mouse_game_view_position(InputVector2 value) noexcept {
    mouse_game_view_position_ = value;
}

void InputDeviceState::add_mouse_delta(InputVector2 value) noexcept {
    mouse_delta_.x += value.x;
    mouse_delta_.y += value.y;
}

void InputDeviceState::add_scroll_delta(InputVector2 value) noexcept {
    scroll_delta_.x += value.x;
    scroll_delta_.y += value.y;
}

void InputDeviceState::append_text_utf8(std::string text) {
    text_input_ += text;
}

void InputDeviceState::set_window_focused(bool focused) noexcept {
    window_focused_ = focused;
    if (!focused) reset();
    else window_focused_ = true;
}

InputButtonPhase InputDeviceState::phase(bool current, bool previous) noexcept {
    if (current && !previous) return InputButtonPhase::Pressed;
    if (current && previous) return InputButtonPhase::Held;
    if (!current && previous) return InputButtonPhase::Released;
    return InputButtonPhase::Up;
}

InputButtonPhase InputDeviceState::key_phase(SenTwinKey key) const noexcept {
    if (!valid_key(key)) return InputButtonPhase::Up;
    const auto index = static_cast<std::size_t>(key);
    return phase(current_keys_[index], previous_keys_[index]);
}

InputButtonPhase InputDeviceState::mouse_button_phase(SenTwinMouseButton button) const noexcept {
    const auto index = static_cast<std::size_t>(button);
    if (index >= current_mouse_.size()) return InputButtonPhase::Up;
    return phase(current_mouse_[index], previous_mouse_[index]);
}

bool InputDeviceState::key_down(SenTwinKey key) const noexcept {
    return valid_key(key) && current_keys_[static_cast<std::size_t>(key)];
}

bool InputDeviceState::mouse_button_down(SenTwinMouseButton button) const noexcept {
    const auto index = static_cast<std::size_t>(button);
    return index < current_mouse_.size() && current_mouse_[index];
}

} // namespace sentwin::input
