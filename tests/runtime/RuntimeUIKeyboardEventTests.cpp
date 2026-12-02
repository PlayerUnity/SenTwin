#include "../../src/runtime/ui/RuntimeUIKeyboardEventSystem.h"
#include "../../src/input/InputRouter.h"

#include <array>
#include <iostream>

using namespace sentwin::input;
using namespace sentwin::runtime::ui;

namespace {

bool check(bool value, const char* message) {
    if (!value) std::cerr << "FAILED: " << message << '\n';
    return value;
}

InputActionAsset make_asset() {
    InputActionAsset asset;
    asset.uuid = "project-input";
    InputActionMapDefinition map;
    map.uuid = "ui-map";
    map.name = "UI";
    InputActionDefinition navigate;
    navigate.uuid = "navigate-action";
    navigate.name = "Navigate";
    navigate.value_type = InputValueType::Axis2D;
    navigate.expected_control_type = InputExpectedControlType::Vector2;
    navigate.bindings = {
        {"navigate-down", "<Keyboard>/downArrow", InputCompositeType::Vector2D,
            InputCompositePart::Down},
        {"navigate-up", "<Keyboard>/upArrow", InputCompositeType::Vector2D,
            InputCompositePart::Up}};
    InputActionDefinition submit;
    submit.uuid = "submit-action";
    submit.name = "Submit";
    submit.value_type = InputValueType::Button;
    submit.expected_control_type = InputExpectedControlType::Button;
    submit.bindings = {{"submit-space", "<Keyboard>/space"}};
    map.actions = {navigate, submit};
    asset.maps = {map};
    return asset;
}

} // namespace

int main() {
    bool passed = true;
    InputActionRuntime actions;
    std::string error;
    passed &= check(actions.set_asset(make_asset(), {}, &error),
        "project UI Action Asset failed to compile");
    RuntimeUIKeyboardEventSystem keyboard;
    keyboard.configure(actions, 7);
    InputDeviceState device;
    device.set_window_focused(true);
    const UIPointerScope scope{"project-a", "scene-a", 1, 2, 3};
    const std::array candidates{
        UIKeyboardCandidate{GameObjectId::from_string("button-a"), {10, 10}},
        UIKeyboardCandidate{GameObjectId::from_string("button-b"), {20, 20}},
        UIKeyboardCandidate{GameObjectId::from_string("button-c"), {30, 30}}};
    const auto sample = [&](bool allowed = true) {
        actions.evaluate(device);
        const auto snapshot = build_input_action_snapshot("project-a", 2, 3,
            device.frame_sequence(), 7, actions, allowed);
        return keyboard.evaluate(scope, candidates, snapshot, allowed);
    };

    device.begin_frame();
    auto result = sample();
    passed &= check(result.selected == candidates[0].button_id,
        "first eligible Button was not selected");
    passed &= check(resolve_button_visual_state(candidates[0].button_id, true,
        {}, candidates[1].button_id, {}, candidates[0].button_id) ==
            UiButtonVisualState::Normal &&
        resolve_button_visual_state(candidates[1].button_id, true,
            {}, candidates[1].button_id, {}, candidates[0].button_id) ==
            UiButtonVisualState::Hovered &&
        resolve_button_visual_state(candidates[0].button_id, true,
            {}, {}, {}, candidates[0].button_id) ==
            UiButtonVisualState::Hovered,
        "mouse hover did not take visual priority over keyboard selection");
    device.begin_frame(); device.set_key(SenTwinKey::Down, true);
    result = sample();
    passed &= check(result.selected == candidates[1].button_id && !result.clicked.valid(),
        "Navigate did not select the next Button");
    device.begin_frame();
    result = sample();
    passed &= check(result.selected == candidates[1].button_id,
        "held Navigate repeated every frame");
    device.begin_frame(); device.set_key(SenTwinKey::Down, false);
    (void)sample();
    device.begin_frame(); device.set_key(SenTwinKey::Down, true);
    result = sample();
    passed &= check(result.selected == candidates[2].button_id,
        "second Navigate press did not advance");
    device.begin_frame(); device.set_key(SenTwinKey::Down, false);
    (void)sample();
    device.begin_frame(); device.set_key(SenTwinKey::Space, true);
    result = sample();
    passed &= check(result.clicked == candidates[2].button_id &&
        result.consume_submit && result.click_pixel.x == 30.0f,
        "project-bound Submit did not click the selected Button once");
    device.begin_frame();
    result = sample();
    passed &= check(!result.clicked.valid() && result.consume_submit,
        "held Submit generated another Click");
    device.begin_frame(); device.set_key(SenTwinKey::Space, false);
    (void)sample();
    device.begin_frame(); device.set_key(SenTwinKey::Space, true);
    result = sample();
    passed &= check(result.clicked == candidates[2].button_id,
        "rapid second Submit press was lost");

    device.begin_frame(); device.set_key(SenTwinKey::Space, false);
    (void)sample();
    device.begin_frame(); actions.evaluate(device);
    auto snapshot = build_input_action_snapshot("project-a", 2, 3,
        device.frame_sequence(), 7, actions);
    result = keyboard.evaluate(scope, std::span(candidates.data(), 2), snapshot, true);
    passed &= check(result.selected == candidates[0].button_id &&
        !result.clicked.valid(), "deleted or disabled selection was not cleared");

    device.begin_frame(); device.set_key(SenTwinKey::Space, true);
    result = sample(false);
    passed &= check(!result.clicked.valid() && !result.selected.valid(),
        "unfocused Game View accepted UI Submit");
    device.begin_frame(); device.set_key(SenTwinKey::Space, false);
    (void)sample();
    passed &= check(actions.set_map_enabled_by_name("UI", false),
        "UI Action Map could not be disabled");
    device.begin_frame();
    result = sample();
    passed &= check(!result.selected.valid() && !result.clicked.valid(),
        "disabled Action Map retained keyboard selection");
    device.begin_frame(); device.set_key(SenTwinKey::Space, true);
    (void)sample();
    passed &= check(actions.set_map_enabled_by_name("UI", true),
        "UI Action Map could not be re-enabled");
    device.begin_frame();
    result = sample();
    passed &= check(!result.clicked.valid(),
        "re-enabled Action Map fired an old held Submit");
    device.begin_frame(); device.set_key(SenTwinKey::Space, false);
    (void)sample();
    device.begin_frame(); device.set_key(SenTwinKey::Space, true);
    result = sample();
    passed &= check(result.clicked.valid(),
        "fresh Submit after Action Map switch did not click");

    device.begin_frame(); actions.evaluate(device);
    snapshot = build_input_action_snapshot("project-a", 2, 3,
        device.frame_sequence(), 7, actions);
    result = keyboard.evaluate({"project-b", "scene-a", 1, 2, 3},
        candidates, snapshot, true);
    passed &= check(!result.clicked.valid() && !result.selected.valid(),
        "old Project snapshot reached new UI scope");
    result = keyboard.evaluate({"project-a", "scene-b", 2, 3, 4},
        candidates, snapshot, true);
    passed &= check(!result.clicked.valid() && !result.selected.valid(),
        "Scene/Play switch retained keyboard selection");
    snapshot.action_asset_generation = 8;
    result = keyboard.evaluate(scope, candidates, snapshot, true);
    passed &= check(!result.clicked.valid() && !result.selected.valid(),
        "old Action Asset Generation was accepted");

    InputRouter router;
    InputRoutingFrameContext route_context;
    route_context.editor_window_valid = true;
    route_context.game_view_visible = true;
    route_context.game_view_focused = true;
    route_context.game_view_size_valid = true;
    route_context.play_active = true;
    route_context.play_session_generation = 2;
    route_context.imgui_text_input_active = true;
    device.begin_frame();
    const auto& routed = router.route_frame(device, route_context);
    passed &= check(!routed.ui_pointer_allowed &&
        routed.runtime.key_phase(SenTwinKey::Space) == InputButtonPhase::Up,
        "Inspector text input was not isolated from Runtime UI");
    route_context.imgui_text_input_active = false;
    device.begin_frame(); device.set_key(SenTwinKey::LeftControl, true);
    const auto& chord = router.route_frame(device, route_context);
    passed &= check(chord.runtime.key_phase(SenTwinKey::Space) == InputButtonPhase::Up,
        "Editor shortcut chord leaked to Runtime UI");
    route_context.game_view_focused = false;
    route_context.scene_view_visible = true;
    route_context.scene_view_focused = true;
    device.begin_frame();
    const auto& scene_routed = router.route_frame(device, route_context);
    passed &= check(!scene_routed.ui_pointer_allowed && !scene_routed.runtime_allowed,
        "Scene View focus leaked to Runtime UI");
    route_context.scene_view_focused = false;
    route_context.game_view_visible = false;
    device.begin_frame();
    const auto& hidden = router.route_frame(device, route_context);
    passed &= check(!hidden.ui_pointer_allowed,
        "hidden Game View accepted Runtime UI keyboard input");
    return passed ? 0 : 1;
}
