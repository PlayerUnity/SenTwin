#include "../../src/runtime/ui/RuntimeUIPointerEventSystem.h"

#include <iostream>
#include <vector>

using namespace sentwin::runtime::ui;
using namespace sentwin::input;

namespace {
bool check(bool ok, const char* message) {
    if (!ok) std::cerr << "FAILED: " << message << '\n';
    return ok;
}

UIDrawCommand command(const char* id, int sort = 0) {
    UIDrawCommand value;
    value.game_object_id = GameObjectId::from_string(id);
    value.canvas_id = GameObjectId::from_string("canvas");
    value.screen_rect = {{0, 0}, {100, 100}};
    value.clip_rect = value.screen_rect;
    value.color = {1, 1, 1, 1};
    value.canvas_sort_order = sort;
    return value;
}

RoutedInputFrame routed(InputDeviceState& device, bool down,
    UiVec2 pixel = {25, 25}, bool allowed = true,
    std::uint64_t play = 1) {
    device.begin_frame();
    device.set_mouse_button(SenTwinMouseButton::Left, down);
    device.set_mouse_game_view_position({pixel.x, pixel.y});
    RoutedInputFrame result;
    result.runtime = device;
    result.source_frame_sequence = device.frame_sequence();
    result.input_generation = 1;
    result.play_session_generation = play;
    result.runtime_allowed = allowed;
    result.ui_pointer_allowed = allowed;
    return result;
}

bool types(const UIPointerFrameResult& result,
    std::initializer_list<UIPointerEventType> expected) {
    if (result.events.size() != expected.size()) return false;
    auto it = expected.begin();
    for (const auto& event : result.events)
        if (event.type != *it++) return false;
    return true;
}
} // namespace

int main() {
    bool passed = true;
    const UIPointerScope scope{"project", "scene", 1, 1, 1};
    const std::vector<UIDrawCommand> one{command("image")};
    InputDeviceState device;
    RuntimeUIPointerEventSystem system;

    auto frame = routed(device, false);
    auto result = system.evaluate(scope, one, {100, 100}, frame);
    passed &= check(types(result, {UIPointerEventType::PointerEnter}),
        "hover did not produce one Enter");
    frame = routed(device, true);
    result = system.evaluate(scope, one, {100, 100}, frame);
    passed &= check(types(result, {UIPointerEventType::PointerDown}) &&
        result.consume_left_button, "press did not capture the UI button");
    const auto filtered = frame.runtime.without_mouse_button(SenTwinMouseButton::Left);
    passed &= check(filtered.mouse_button_phase(SenTwinMouseButton::Left) ==
        InputButtonPhase::Up,
        "UI-owned press leaked into gameplay button input");
    const auto repeated = system.evaluate(scope, one, {100, 100}, frame);
    passed &= check(repeated.events.empty(), "same frame produced duplicate events");
    frame = routed(device, false);
    result = system.evaluate(scope, one, {100, 100}, frame);
    passed &= check(types(result, {UIPointerEventType::PointerUp,
        UIPointerEventType::Click}) && result.consume_left_button,
        "same-target release did not produce Up then Click");
    int quick_clicks = 1;
    for (int i = 0; i < 3; ++i) {
        frame = routed(device, true);
        result = system.evaluate(scope, one, {100, 100}, frame);
        passed &= check(types(result, {UIPointerEventType::PointerDown}),
            "rapid press did not produce exactly one Down");
        frame = routed(device, false);
        result = system.evaluate(scope, one, {100, 100}, frame);
        if (types(result, {UIPointerEventType::PointerUp,
                UIPointerEventType::Click})) ++quick_clicks;
    }
    passed &= check(quick_clicks == 4,
        "rapid clicks were dropped or duplicated");
    frame = routed(device, false, {150, 150});
    result = system.evaluate(scope, one, {100, 100}, frame);
    passed &= check(types(result, {UIPointerEventType::PointerExit}) &&
        !result.consume_left_button, "leave did not produce Exit");

    system.reset(); device.reset();
    frame = routed(device, true);
    (void)system.evaluate(scope, one, {100, 100}, frame);
    frame = routed(device, true, {150, 150});
    result = system.evaluate(scope, one, {100, 100}, frame);
    passed &= check(types(result, {UIPointerEventType::PointerExit}) &&
        result.consume_left_button, "drag-out lost UI ownership");
    frame = routed(device, false);
    result = system.evaluate(scope, one, {100, 100}, frame);
    passed &= check(types(result, {UIPointerEventType::PointerEnter,
        UIPointerEventType::PointerUp}),
        "drag out and back incorrectly generated Click");

    system.reset(); device.reset();
    frame = routed(device, true);
    (void)system.evaluate(scope, one, {100, 100}, frame);
    frame = routed(device, false, {25, 25}, false);
    result = system.evaluate(scope, one, {100, 100}, frame);
    passed &= check(result.events.empty() && !system.pressed_target().valid(),
        "focus loss failed to cancel press");

    system.reset(); device.reset();
    frame = routed(device, true);
    (void)system.evaluate(scope, one, {100, 100}, frame);
    const std::vector<UIDrawCommand> none;
    frame = routed(device, false);
    result = system.evaluate(scope, none, {100, 100}, frame);
    passed &= check(result.events.empty() && result.consume_left_button,
        "deleted target received Up or Click");

    system.reset(); device.reset();
    frame = routed(device, true);
    (void)system.evaluate(scope, one, {100, 100}, frame);
    auto disabled = one;
    disabled[0].active = false; // Disabled Canvas is absent from the draw list.
    frame = routed(device, false);
    result = system.evaluate(scope, disabled, {100, 100}, frame);
    passed &= check(result.events.empty() && result.consume_left_button,
        "disabled Canvas target received Up or Click");

    system.reset(); device.reset();
    const std::vector<UIDrawCommand> overlap{command("back"), command("front", 5)};
    frame = routed(device, true);
    result = system.evaluate(scope, overlap, {100, 100}, frame);
    passed &= check(result.events.size() == 2 &&
        result.events[0].target == GameObjectId::from_string("front") &&
        result.events[1].target == GameObjectId::from_string("front"),
        "overlapping target did not match paint order");
    frame = routed(device, false);
    result = system.evaluate({"project", "new-scene", 2, 2, 1},
        overlap, {100, 100}, frame);
    passed &= check(!system.pressed_target().valid() &&
        !types(result, {UIPointerEventType::PointerUp,
            UIPointerEventType::Click}),
        "Scene/Play switch retained old press");

    system.reset(); device.reset();
    frame = routed(device, true);
    (void)system.evaluate(scope, one, {100, 100}, frame);
    frame = routed(device, true, {25, 25}, false);
    (void)system.evaluate(scope, one, {100, 100}, frame);
    passed &= check(!system.pressed_target().valid(),
        "Pause did not clear pending press");
    system.reset();
    passed &= check(!system.pressed_target().valid(),
        "repeated Stop/reset was not idempotent");
    return passed ? 0 : 1;
}
