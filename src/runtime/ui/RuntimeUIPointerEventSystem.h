#pragma once

#include "UIHitTester.h"

#include <span>
#include <string>
#include <vector>

namespace sentwin::runtime::ui {

enum class UIPointerEventType : std::uint8_t {
    PointerEnter, PointerExit, PointerDown, PointerUp, Click, TextChanged, TextEndEdit, TextSubmit
};

// Events contain values and stable identities only. A later dispatcher must
// revalidate the target before invoking a Behavior or Script callback.
struct UIPointerEvent {
    UIPointerEventType type = UIPointerEventType::PointerEnter;
    GameObjectId target;
    UiVec2 pixel{};
    std::uint64_t frame_sequence = 0;
    std::uint64_t component_identity = 0;
    GameObjectId canvas_id;
};

struct UIPointerScope {
    std::string project_uuid;
    std::string scene_identity;
    std::uint64_t scene_generation = 0;
    std::uint64_t play_session_generation = 0;
    std::uint64_t input_generation = 0;
    std::uint64_t runtime_epoch = 0;

    bool operator==(const UIPointerScope&) const = default;
};
struct UiPointerTarget {
    GameObjectId object, canvas;
    std::uint64_t identity = 0;
};
struct UiResolvedPointer {
    UIPointerScope scope;
    UiPointerTarget hit;
};

struct UIPointerFrameResult {
    std::vector<UIPointerEvent> events;
    // The left button is owned from UI press through release, even if a drag
    // leaves the target and cancels Click.
    bool consume_left_button = false;
};

class RuntimeUIPointerEventSystem {
public:
    [[nodiscard]] UIPointerFrameResult evaluate(
        const UIPointerScope& scope,
        std::span<const UIDrawCommand> draw_commands,
        UiVec2 game_view_size,
        const sentwin::input::RoutedInputFrame& frame);
    void reset() noexcept;
    UIPointerFrameResult evaluate_resolved(const UIPointerScope&, std::span<const UiPointerTarget>,
        const UiResolvedPointer&, UiVec2 extent, const sentwin::input::RoutedInputFrame&);

    [[nodiscard]] const GameObjectId& hovered_target() const noexcept { return hovered_; }
    [[nodiscard]] const GameObjectId& pressed_target() const noexcept { return pressed_; }

private:
    UIPointerScope scope_;
    GameObjectId hovered_;
    GameObjectId pressed_;
    GameObjectId pressed_canvas_;
    std::uint64_t pressed_identity_ = 0;
    std::uint64_t last_frame_sequence_ = 0;
    bool has_scope_ = false;
    bool owns_left_button_ = false;
    bool click_eligible_ = false;
};

} // namespace sentwin::runtime::ui
