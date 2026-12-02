#pragma once

#include "../runtime/ui/RuntimeUiTypes.h"
#include "../scene/GameObjectId.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace sentwin::editor {
struct UIEditorPickScope {
    std::string project, scene;
    std::uint64_t generation = 0;
    bool playing = false;
    bool operator==(const UIEditorPickScope&) const = default;
};
struct UIEditorPickView {
    GameObjectId canvas;
    runtime::ui::UiVec2 origin{}, workspace_size{}, resolution{};
    float zoom = 1, dpi = 1;
    bool operator==(const UIEditorPickView&) const = default;
};
enum class UIEditorSelectionIntent { None, Replace, Toggle, Add, Clear };
struct UIEditorPointerInput {
    runtime::ui::UiVec2 position{}; // screen coordinates / Editor DPI (logical pixels)
    bool pressed = false, down = false, released = false;
    bool control = false, shift = false;
    bool enabled = true, can_drag = true, crossed_drag_threshold = false, click_allowed = true;
    float drag_threshold = 6;
    int resize_handle = -1;
};
struct UIEditorPointerIntent {
    UIEditorSelectionIntent selection = UIEditorSelectionIntent::None;
    GameObjectId target;
    bool begin_drag = false;
    runtime::ui::UiVec2 press_position{};
    int resize_handle = -1;
};

// Pure pointer arbitration. Owns no Scene, Selection, commands or frame borrows.
// The panel owns this state; callers acknowledge only its own Selection writes.
class UIEditorInteraction {
public:
    static constexpr float click_tolerance = 4; // logical pixels, no double-click timeout
    void reset() { *this = UIEditorInteraction{}; }
    void synchronize(const UIEditorPickScope& scope, std::uint64_t selection_serial) {
        if (!initialized_ || scope != scope_ || selection_serial != selection_serial_) reset();
        scope_ = scope; selection_serial_ = selection_serial; initialized_ = true;
    }
    void acknowledge_selection(std::uint64_t serial) { selection_serial_ = serial; }
    bool pending() const noexcept { return pending_; }
    bool dragging() const noexcept { return dragging_; }
    const GameObjectId& canvas() const noexcept { return view_.canvas; }
    bool awaiting_menu_click() const noexcept { return menu_continuation_; }
    bool continue_from_menu(const UIEditorPickView& view, std::span<const GameObjectId> candidates,
        runtime::ui::UiVec2 position, const GameObjectId& chosen) {
        const auto found = std::find(candidates.begin(), candidates.end(), chosen);
        if (!initialized_ || found == candidates.end()) { reset(); return false; }
        clear_gesture(); view_ = view; candidates_.assign(candidates.begin(), candidates.end());
        last_click_ = position; index_ = static_cast<std::size_t>(found - candidates.begin());
        cycle_ = menu_continuation_ = true; return true;
    }

    UIEditorPointerIntent update(const UIEditorPickView& view, const UIEditorPointerInput& input,
        std::span<const GameObjectId> candidates, const GameObjectId& primary) {
        UIEditorPointerIntent out;
        if (!initialized_ || scope_.project.empty() || scope_.scene.empty() || !scope_.generation ||
            !input.enabled || !std::isfinite(input.position.x) || !std::isfinite(input.position.y) ||
            !std::isfinite(view.dpi) || view.dpi <= 0) {
            reset(); return out;
        }
        if (view != view_) { clear_gesture(); clear_cycle(); view_ = view; }
        if (menu_continuation_ && !input.pressed) return out;
        menu_continuation_ = false;
        const auto same_candidates = [&] {
            return candidates.size() == candidates_.size() &&
                std::equal(candidates.begin(), candidates.end(), candidates_.begin());
        };
        if (!pending_) {
            if (cycle_ && (distance_squared(input.position, last_click_) > click_tolerance * click_tolerance ||
                !same_candidates())) clear_cycle();
            if (!input.pressed) return out;
            if (!same_candidates()) clear_cycle();
            candidates_.assign(candidates.begin(), candidates.end());
            press_ = input.position; pending_ = true; handle_ = input.resize_handle;
            control_ = input.control; shift_ = input.shift;
            if (handle_ >= 0) { target_ = primary; clear_cycle(); }
            else {
                target_ = std::find(candidates.begin(), candidates.end(), primary) != candidates.end()
                    ? primary : candidates.empty() ? GameObjectId{} : candidates.front();
                if (control_ || shift_) clear_cycle();
            }
        }
        // Even a temporary excursion/change breaks the cycle. It does not
        // release the pending drag capture or change its stable target.
        if (!dragging_ && (!same_candidates() || (cycle_ &&
            distance_squared(input.position, last_click_) > click_tolerance * click_tolerance))) clear_cycle();
        const bool crossed = input.crossed_drag_threshold ||
            distance_squared(input.position, press_) > input.drag_threshold * input.drag_threshold;
        if (!dragging_ && crossed) {
            dragging_ = true; clear_cycle();
            // A modified gesture is selection-only; moving it must not move UI.
            if (input.down && input.can_drag && !control_ && !shift_ && target_.valid()) {
                out.begin_drag = true; out.target = target_; out.press_position = press_; out.resize_handle = handle_;
                if (primary != target_) out.selection = UIEditorSelectionIntent::Replace;
            }
        }
        if (input.released) {
            if (!dragging_ && input.click_allowed && same_candidates() && handle_ < 0) {
                if (candidates_.empty()) { clear_cycle(); if (!control_ && !shift_) out.selection = UIEditorSelectionIntent::Clear; }
                else if (control_ || shift_) {
                    out.target = candidates_.front();
                    out.selection = control_ ? UIEditorSelectionIntent::Toggle : UIEditorSelectionIntent::Add;
                } else {
                    if (distance_squared(input.position, last_click_) > click_tolerance * click_tolerance) clear_cycle();
                    index_ = cycle_ ? (index_ + 1) % candidates_.size() : 0;
                    cycle_ = true; last_click_ = input.position;
                    out.target = candidates_[index_]; out.selection = UIEditorSelectionIntent::Replace;
                }
            } else if (!dragging_) clear_cycle();
            clear_gesture();
        } else if (!input.down) { clear_gesture(); clear_cycle(); }
        return out;
    }
private:
    static float distance_squared(runtime::ui::UiVec2 a, runtime::ui::UiVec2 b) {
        const float x = a.x - b.x, y = a.y - b.y; return x * x + y * y;
    }
    void clear_cycle() { cycle_ = menu_continuation_ = false; index_ = 0; }
    void clear_gesture() { pending_ = dragging_ = false; target_ = {}; handle_ = -1; }
    UIEditorPickScope scope_;
    UIEditorPickView view_;
    std::uint64_t selection_serial_ = 0;
    std::vector<GameObjectId> candidates_;
    runtime::ui::UiVec2 last_click_{}, press_{};
    GameObjectId target_;
    std::size_t index_ = 0;
    int handle_ = -1;
    bool initialized_ = false, pending_ = false, dragging_ = false, cycle_ = false;
    bool control_ = false, shift_ = false;
    bool menu_continuation_ = false;
};
} // namespace sentwin::editor
