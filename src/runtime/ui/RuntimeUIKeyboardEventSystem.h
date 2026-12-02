#pragma once

#include "RuntimeUIPointerEventSystem.h"
#include "../../input/InputActionSnapshot.h"

#include <cstdint>
#include <span>
#include <vector>

namespace sentwin::runtime::ui {

struct UIKeyboardCandidate {
    GameObjectId button_id;
    UiVec2 center{};
};

struct UIKeyboardFrameResult {
    GameObjectId selected;
    GameObjectId pressed;
    GameObjectId clicked;
    UiVec2 click_pixel{};
    bool consume_navigate = false;
    bool consume_submit = false;
};

// One visual focus source at a time: pointer press > keyboard press > pointer
// hover > keyboard selection. Keyboard Submit still targets its own selection.
[[nodiscard]] inline UiButtonVisualState resolve_button_visual_state(
    GameObjectId button, bool enabled,
    GameObjectId pointer_pressed, GameObjectId pointer_hovered,
    GameObjectId keyboard_pressed, GameObjectId keyboard_selected) noexcept {
    if (!enabled) return UiButtonVisualState::Disabled;
    const auto pressed = pointer_pressed.valid() ? pointer_pressed : keyboard_pressed;
    if (pressed == button) return UiButtonVisualState::Pressed;
    const auto hovered = pointer_hovered.valid() ? pointer_hovered : keyboard_selected;
    return hovered == button ? UiButtonVisualState::Hovered : UiButtonVisualState::Normal;
}

// Keyboard selection follows stable UI paint order. Left/Up select the
// previous Button; Right/Down select the next. No physical key is known here.
class RuntimeUIKeyboardEventSystem {
public:
    void configure(const sentwin::input::InputActionRuntime& actions,
        std::uint64_t asset_generation) noexcept;
    [[nodiscard]] UIKeyboardFrameResult evaluate(const UIPointerScope& scope,
        std::span<const UIKeyboardCandidate> candidates,
        const sentwin::input::InputActionSnapshot& snapshot,
        bool game_view_keyboard_allowed) noexcept;
    void reset() noexcept;

    [[nodiscard]] GameObjectId selected_target() const noexcept { return selected_; }
    [[nodiscard]] GameObjectId pressed_target() const noexcept { return pressed_; }
    [[nodiscard]] std::uint64_t submit_action_hash() const noexcept {
        return submit_hash_;
    }
    [[nodiscard]] std::uint64_t navigate_action_hash() const noexcept {
        return navigate_hash_;
    }

private:
    [[nodiscard]] const sentwin::input::InputActionStateSnapshot* action_state(
        const sentwin::input::InputActionSnapshot& snapshot,
        std::uint32_t index, std::uint64_t hash) const noexcept;

    UIPointerScope scope_;
    GameObjectId selected_;
    GameObjectId pressed_;
    std::uint64_t last_frame_sequence_ = 0;
    std::uint64_t asset_generation_ = 0;
    std::uint64_t navigate_hash_ = 0;
    std::uint64_t submit_hash_ = 0;
    std::uint32_t navigate_index_ = UINT32_MAX;
    std::uint32_t submit_index_ = UINT32_MAX;
    int last_navigation_direction_ = 0;
    bool has_scope_ = false;
    bool actions_were_unavailable_ = false;
    bool ignore_submit_until_released_ = false;
};

} // namespace sentwin::runtime::ui
