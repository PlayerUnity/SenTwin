#pragma once

#include "InputTypes.h"

#include <array>
#include <cstdint>
#include <string>

namespace sentwin::input {

class InputDeviceState {
public:
    using KeyState = std::array<bool, sentwin_key_count()>;
    using MouseState = std::array<bool, sentwin_mouse_button_count()>;

    void begin_frame();
    void end_frame() noexcept { frame_open_ = false; }
    void reset() noexcept;
    [[nodiscard]] InputDeviceState neutralized_for_routing() const;
    [[nodiscard]] InputDeviceState neutralized_keyboard() const;
    [[nodiscard]] InputDeviceState without_button_edges() const;
    [[nodiscard]] InputDeviceState without_mouse_button(SenTwinMouseButton button) const;

    [[nodiscard]] InputDeviceState suppress_controls(const KeyState&, const MouseState&, bool clear_transients) const;
    bool set_key(SenTwinKey key, bool down) noexcept;
    bool set_mouse_button(SenTwinMouseButton button, bool down) noexcept;
    void set_mouse_window_position(InputVector2 value) noexcept;
    void set_mouse_game_view_position(InputVector2 value) noexcept;
    void add_mouse_delta(InputVector2 value) noexcept;
    void add_scroll_delta(InputVector2 value) noexcept;
    void append_text_utf8(std::string text);
    void set_window_focused(bool focused) noexcept;

    [[nodiscard]] InputButtonPhase key_phase(SenTwinKey key) const noexcept;
    [[nodiscard]] InputButtonPhase mouse_button_phase(SenTwinMouseButton button) const noexcept;
    [[nodiscard]] bool key_down(SenTwinKey key) const noexcept;
    [[nodiscard]] bool mouse_button_down(SenTwinMouseButton button) const noexcept;
    [[nodiscard]] const KeyState& current_keys() const noexcept { return current_keys_; }
    [[nodiscard]] const KeyState& previous_keys() const noexcept { return previous_keys_; }
    [[nodiscard]] const MouseState& current_mouse_buttons() const noexcept { return current_mouse_; }
    [[nodiscard]] const MouseState& previous_mouse_buttons() const noexcept { return previous_mouse_; }
    [[nodiscard]] InputVector2 mouse_window_position() const noexcept { return mouse_window_position_; }
    [[nodiscard]] InputVector2 mouse_game_view_position() const noexcept { return mouse_game_view_position_; }
    [[nodiscard]] InputVector2 mouse_delta() const noexcept { return mouse_delta_; }
    [[nodiscard]] InputVector2 scroll_delta() const noexcept { return scroll_delta_; }
    [[nodiscard]] const std::string& text_input() const noexcept { return text_input_; }
    [[nodiscard]] bool window_focused() const noexcept { return window_focused_; }
    [[nodiscard]] std::uint64_t frame_sequence() const noexcept { return frame_sequence_; }
    [[nodiscard]] bool frame_open() const noexcept { return frame_open_; }

private:
    static InputButtonPhase phase(bool current, bool previous) noexcept;

    KeyState current_keys_{};
    KeyState previous_keys_{};
    MouseState current_mouse_{};
    MouseState previous_mouse_{};
    InputVector2 mouse_window_position_{};
    InputVector2 mouse_game_view_position_{};
    InputVector2 mouse_delta_{};
    InputVector2 scroll_delta_{};
    std::string text_input_;
    bool window_focused_ = false;
    bool frame_open_ = false;
    std::uint64_t frame_sequence_ = 0;
};

} // namespace sentwin::input
