#pragma once

#include "InputDeviceState.h"

#include <array>
#include <cstdint>
#include <optional>

namespace sentwin::input {

enum class RuntimeInputInvalidationReason : std::uint8_t {
    Stop,
    SceneChanged,
    ProjectChanged,
    WindowFocusLost,
    PlaySessionChanged
};

struct InputRoutingFrameContext {
    bool editor_window_valid = false;
    bool imgui_text_input_active = false;
    bool editor_workspace_input_captured = false;
    bool scene_view_visible = false;
    bool scene_view_hovered = false;
    bool scene_view_focused = false;
    bool scene_camera_captured = false;
    bool game_view_visible = false;
    bool game_view_focused = false;
    bool game_view_size_valid = false;
    bool play_active = false;
    bool paused = false;
    bool stepping = false;
    bool cursor_locked = false;
    bool runtime_text_focus = false;
    bool runtime_text_uses_super = false;
    std::uint64_t play_session_generation = 0;
};

struct RoutedInputFrame {
    InputDeviceState editor;
    InputDeviceState scene_view;
    InputDeviceState game_view;
    InputDeviceState runtime;
    std::uint64_t input_generation = 1;
    std::uint64_t play_session_generation = 0;
    std::uint64_t source_frame_sequence = 0;
    bool editor_shortcuts_allowed = false;
    bool scene_camera_allowed = false;
    bool runtime_allowed = false;
    bool ui_pointer_allowed = false;
};

struct PlayerInputRoutingContext {
    bool viewport_visible = true;
    bool viewport_size_valid = false;
    bool runtime_active = false;
    bool paused = false;
    bool stepping = false;
    bool cursor_locked = false;
    std::uint64_t session_generation = 0;
    InputVector2 pointer_position_pixels; // Host converts logical/DPI coordinates.
};

class InputRouter {
public:
    void set_enabled(InputRoutingContext context, bool enabled) noexcept;
    void set_focused(InputRoutingContext context, bool focused) noexcept;
    [[nodiscard]] bool accepts(InputRoutingContext context) const noexcept;
    [[nodiscard]] InputDeviceState route(
        InputRoutingContext context, const InputDeviceState& source) const;
    [[nodiscard]] const RoutedInputFrame& route_frame(
        const InputDeviceState& source, const InputRoutingFrameContext& context);
    [[nodiscard]] const RoutedInputFrame& route_player_frame(
        const InputDeviceState& source, const PlayerInputRoutingContext& context);
    [[nodiscard]] std::optional<RoutedInputFrame> consume_runtime_frame(
        std::uint64_t expected_play_session_generation);
    // Scene boundaries quarantine held gestures until release, including UI mouse presses.
    void suppress_held_controls(const InputDeviceState& source) noexcept;
    void invalidate_runtime(RuntimeInputInvalidationReason reason) noexcept;
    [[nodiscard]] bool is_current(std::uint64_t input_generation,
                                  std::uint64_t play_session_generation) const noexcept;
    [[nodiscard]] std::uint64_t input_generation() const noexcept { return input_generation_; }
    [[nodiscard]] const RoutedInputFrame& last_frame() const noexcept { return last_frame_; }
    void reset() noexcept;

private:
    std::array<bool, static_cast<std::size_t>(InputRoutingContext::Count)> enabled_{};
    std::array<bool, static_cast<std::size_t>(InputRoutingContext::Count)> focused_{};
    RoutedInputFrame last_frame_{};
    std::uint64_t input_generation_ = 1;
    bool runtime_frame_consumed_ = true;
    bool runtime_was_paused_ = false;
    bool suppress_runtime_edges_once_ = false;
    InputDeviceState::KeyState suppressed_keys_{};
    InputDeviceState::MouseState suppressed_mouse_{};
    bool clear_scene_transients_once_ = false;
    bool window_focus_invalidated_ = false;
    std::uint64_t published_source_sequence_ = 0;
    std::uint64_t published_play_session_generation_ = 0;
};

} // namespace sentwin::input
