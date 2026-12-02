#pragma once

namespace sentwin::editor {

constexpr bool should_route_scene_shortcuts(
    bool control_down,
    bool imgui_wants_text_input,
    bool text_edit_session_active,
    bool modal_or_picker_active = false) noexcept {
    return control_down && !imgui_wants_text_input &&
        !text_edit_session_active && !modal_or_picker_active;
}

} // namespace sentwin::editor
