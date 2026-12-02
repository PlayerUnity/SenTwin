#include "InputRouter.h"

namespace sentwin::input {

void InputRouter::set_enabled(InputRoutingContext context, bool enabled) noexcept {
    enabled_[static_cast<std::size_t>(context)] = enabled;
}

void InputRouter::set_focused(InputRoutingContext context, bool focused) noexcept {
    focused_[static_cast<std::size_t>(context)] = focused;
}

bool InputRouter::accepts(InputRoutingContext context) const noexcept {
    const auto index = static_cast<std::size_t>(context);
    return index < enabled_.size() && enabled_[index] && focused_[index];
}

InputDeviceState InputRouter::route(
    InputRoutingContext context, const InputDeviceState& source) const {
    if (accepts(context)) return source;
    return source.neutralized_for_routing();
}

const RoutedInputFrame& InputRouter::route_frame(
    const InputDeviceState& source, const InputRoutingFrameContext& context) {
    const bool was_runtime_allowed = last_frame_.runtime_allowed;
    if (!source.window_focused()) {
        if (!window_focus_invalidated_) {
            invalidate_runtime(RuntimeInputInvalidationReason::WindowFocusLost);
            window_focus_invalidated_ = true;
        }
    } else {
        window_focus_invalidated_ = false;
    }

    const bool scene_target = !context.editor_workspace_input_captured && source.window_focused() && context.scene_view_visible &&
        (context.scene_view_hovered || context.scene_view_focused || context.scene_camera_captured);
    const bool game_target = !context.editor_workspace_input_captured && source.window_focused() && context.play_active &&
        context.game_view_visible && context.game_view_size_valid &&
        (context.game_view_focused || context.cursor_locked) && !scene_target;
    const bool runtime_target = game_target && (!context.paused || context.stepping);

    if (runtime_was_paused_ && !context.paused) suppress_runtime_edges_once_ = true;
    runtime_was_paused_ = context.paused;

    last_frame_ = {};
    last_frame_.input_generation = input_generation_;
    last_frame_.play_session_generation = context.play_session_generation;
    last_frame_.source_frame_sequence = source.frame_sequence();
    last_frame_.editor_shortcuts_allowed = source.window_focused() &&
        context.editor_window_valid && !context.imgui_text_input_active && !context.editor_workspace_input_captured;
    last_frame_.scene_camera_allowed = scene_target;
    last_frame_.runtime_allowed = runtime_target;
    last_frame_.ui_pointer_allowed = runtime_target &&
        context.game_view_focused && !context.scene_camera_captured &&
        !context.imgui_text_input_active;
    last_frame_.editor = source;
    last_frame_.scene_view = scene_target ? source : source.neutralized_for_routing();
    last_frame_.game_view = game_target ? source : source.neutralized_for_routing();
    last_frame_.runtime = runtime_target ? source : source.neutralized_for_routing();
    last_frame_.runtime = last_frame_.runtime.suppress_controls(suppressed_keys_, suppressed_mouse_, clear_scene_transients_once_);
    // Suppress the release sample as well: it still belongs to A's gesture.
    for (std::size_t i = 0; i < suppressed_keys_.size(); ++i) suppressed_keys_[i] = suppressed_keys_[i] && source.current_keys()[i];
    for (std::size_t i = 0; i < suppressed_mouse_.size(); ++i) suppressed_mouse_[i] = suppressed_mouse_[i] && source.current_mouse_buttons()[i];
    if (runtime_target) {
        last_frame_.game_view = last_frame_.runtime;
        clear_scene_transients_once_ = false;
    }
    const bool system_chord = source.key_down(SenTwinKey::LeftAlt) || source.key_down(SenTwinKey::RightAlt) ||
        (!context.runtime_text_uses_super && (source.key_down(SenTwinKey::LeftSuper) || source.key_down(SenTwinKey::RightSuper)));
    if (context.runtime_text_focus && runtime_target && !context.imgui_text_input_active && !system_chord) {
        last_frame_.editor_shortcuts_allowed = false;
        last_frame_.editor = last_frame_.editor.neutralized_keyboard();
    }

    // Text widgets own keyboard input. Editor Ctrl/Super chords also never become gameplay.
    const bool editor_chord = context.editor_window_valid && (source.key_down(SenTwinKey::LeftControl) ||
        source.key_down(SenTwinKey::RightControl) || source.key_down(SenTwinKey::LeftSuper) ||
        source.key_down(SenTwinKey::RightSuper));
    if (context.imgui_text_input_active || (editor_chord && !context.runtime_text_focus))
        last_frame_.runtime = last_frame_.runtime.neutralized_keyboard();
    if (context.imgui_text_input_active)
        last_frame_.scene_view = last_frame_.scene_view.neutralized_keyboard();
    if (suppress_runtime_edges_once_ && runtime_target) {
        last_frame_.runtime = last_frame_.runtime.without_button_edges();
        suppress_runtime_edges_once_ = false;
    }
    const bool new_runtime_sample =
        source.frame_sequence() != published_source_sequence_ ||
        context.play_session_generation != published_play_session_generation_ ||
        (!was_runtime_allowed && runtime_target);
    if (new_runtime_sample) runtime_frame_consumed_ = !runtime_target;
    else if (!runtime_target) runtime_frame_consumed_ = true;
    published_source_sequence_ = source.frame_sequence();
    published_play_session_generation_ = context.play_session_generation;
    return last_frame_;
}

std::optional<RoutedInputFrame> InputRouter::consume_runtime_frame(
    std::uint64_t expected_play_session_generation) {
    if (runtime_frame_consumed_ || !last_frame_.runtime_allowed ||
        !is_current(last_frame_.input_generation, expected_play_session_generation))
        return std::nullopt;
    runtime_frame_consumed_ = true;
    return last_frame_;
}

const RoutedInputFrame& InputRouter::route_player_frame(
    const InputDeviceState& source, const PlayerInputRoutingContext& context) {
    InputRoutingFrameContext route;
    route.game_view_visible = context.viewport_visible;
    route.game_view_size_valid = context.viewport_size_valid;
    route.game_view_focused = source.window_focused();
    route.play_active = context.runtime_active && context.session_generation != 0;
    route.paused = context.paused;
    route.stepping = context.stepping;
    route.cursor_locked = context.cursor_locked;
    route.play_session_generation = context.session_generation;
    auto pixels = source;
    pixels.set_mouse_game_view_position(context.pointer_position_pixels);
    return route_frame(pixels, route);
}

void InputRouter::suppress_held_controls(const InputDeviceState& source) noexcept {
    suppressed_keys_ = source.current_keys(); suppressed_mouse_ = source.current_mouse_buttons();
    clear_scene_transients_once_ = true;
    invalidate_runtime(RuntimeInputInvalidationReason::SceneChanged);
}

void InputRouter::invalidate_runtime(RuntimeInputInvalidationReason) noexcept {
    ++input_generation_;
    if (input_generation_ == 0) input_generation_ = 1;
    runtime_frame_consumed_ = true;
    suppress_runtime_edges_once_ = true;
    last_frame_.runtime = last_frame_.runtime.neutralized_for_routing();
    last_frame_.runtime_allowed = false;
    last_frame_.ui_pointer_allowed = false;
    last_frame_.input_generation = input_generation_;
}

bool InputRouter::is_current(std::uint64_t input_generation,
                             std::uint64_t play_session_generation) const noexcept {
    return input_generation == input_generation_ &&
        play_session_generation == last_frame_.play_session_generation;
}

void InputRouter::reset() noexcept {
    suppressed_keys_.fill(false); suppressed_mouse_.fill(false); clear_scene_transients_once_ = false;
    enabled_.fill(false);
    focused_.fill(false);
    invalidate_runtime(RuntimeInputInvalidationReason::Stop);
    last_frame_ = {};
    last_frame_.input_generation = input_generation_;
    runtime_was_paused_ = false;
}

} // namespace sentwin::input
