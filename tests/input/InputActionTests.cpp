#include "input/InputActionRuntime.h"
#include "input/InputActionSnapshot.h"

#include <cassert>
#include <iostream>
#ifdef _WIN32
#include <crtdbg.h>
#endif

namespace {

using namespace sentwin::input;

InputBindingDefinition binding(
    std::string uuid, std::string path,
    InputCompositeType composite = InputCompositeType::None,
    InputCompositePart part = InputCompositePart::None) {
    InputBindingDefinition result;
    result.uuid = std::move(uuid);
    result.control_path = std::move(path);
    result.composite_type = composite;
    result.composite_part = part;
    return result;
}

InputActionAsset make_asset() {
    InputActionAsset asset{"asset.gameplay", "Gameplay", {}};
    InputActionMapDefinition map;
    map.uuid = "map.player";
    map.name = "Player";

    InputActionDefinition jump;
    jump.uuid = "action.jump";
    jump.name = "Jump";
    jump.value_type = InputValueType::Button;
    jump.expected_control_type = InputExpectedControlType::Button;
    jump.bindings.push_back(binding("binding.jump.space", "<Keyboard>/space"));
    jump.bindings.push_back(binding("binding.jump.mouse", "<Mouse>/leftButton"));

    InputActionDefinition throttle;
    throttle.uuid = "action.throttle";
    throttle.name = "Throttle";
    throttle.value_type = InputValueType::Axis1D;
    throttle.expected_control_type = InputExpectedControlType::Axis1D;
    throttle.bindings.push_back(binding(
        "binding.throttle.negative", "<Keyboard>/a",
        InputCompositeType::Axis1D, InputCompositePart::Negative));
    throttle.bindings.push_back(binding(
        "binding.throttle.positive", "<Keyboard>/d",
        InputCompositeType::Axis1D, InputCompositePart::Positive));
    throttle.bindings.back().scale = 0.5f;
    throttle.bindings.push_back(binding(
        "binding.throttle.disabled", "<Keyboard>/space",
        InputCompositeType::Axis1D, InputCompositePart::Positive));
    throttle.bindings.back().enabled = false;

    InputActionDefinition move;
    move.uuid = "action.move";
    move.name = "Move";
    move.value_type = InputValueType::Axis2D;
    move.expected_control_type = InputExpectedControlType::Vector2;
    move.bindings.push_back(binding("binding.move.up", "<Keyboard>/w",
        InputCompositeType::Vector2D, InputCompositePart::Up));
    move.bindings.push_back(binding("binding.move.down", "<Keyboard>/s",
        InputCompositeType::Vector2D, InputCompositePart::Down));
    move.bindings.push_back(binding("binding.move.left", "<Keyboard>/a",
        InputCompositeType::Vector2D, InputCompositePart::Left));
    move.bindings.push_back(binding("binding.move.right", "<Keyboard>/d",
        InputCompositeType::Vector2D, InputCompositePart::Right));

    InputActionDefinition look;
    look.uuid = "action.look";
    look.name = "Look";
    look.value_type = InputValueType::Axis2D;
    look.expected_control_type = InputExpectedControlType::Vector2;
    look.bindings.push_back(binding("binding.look.delta", "<Mouse>/delta"));

    InputActionDefinition pointer;
    pointer.uuid = "action.pointer";
    pointer.name = "Pointer";
    pointer.value_type = InputValueType::Axis2D;
    pointer.expected_control_type = InputExpectedControlType::Vector2;
    pointer.bindings.push_back(binding("binding.pointer.position", "<Mouse>/position"));

    InputActionDefinition scroll;
    scroll.uuid = "action.scroll";
    scroll.name = "Scroll";
    scroll.value_type = InputValueType::Axis2D;
    scroll.expected_control_type = InputExpectedControlType::Vector2;
    scroll.bindings.push_back(binding("binding.pointer.scroll", "<Mouse>/scroll"));

    InputActionDefinition aim;
    aim.uuid = "action.aim";
    aim.name = "Aim";
    aim.value_type = InputValueType::Button;
    aim.expected_control_type = InputExpectedControlType::Button;
    aim.bindings.push_back(binding("binding.aim.right", "<Mouse>/rightButton"));

    InputActionDefinition sprint;
    sprint.uuid = "action.sprint";
    sprint.name = "Sprint";
    sprint.value_type = InputValueType::Button;
    sprint.expected_control_type = InputExpectedControlType::Button;
    sprint.bindings.push_back(binding("binding.sprint.shift", "<Keyboard>/leftShift"));

    InputActionDefinition inverted;
    inverted.uuid = "action.inverted";
    inverted.name = "Inverted Axis";
    inverted.value_type = InputValueType::Axis1D;
    inverted.expected_control_type = InputExpectedControlType::Axis1D;
    inverted.bindings.push_back(binding("binding.inverted.d", "<Keyboard>/d"));
    inverted.bindings.back().scale = 0.25f;
    inverted.bindings.back().invert = true;

    map.actions = {jump, throttle, move, look, pointer, scroll, aim, sprint, inverted};
    asset.maps.push_back(std::move(map));
    return asset;
}

} // namespace

int main() {
#ifdef _WIN32
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif
    using namespace sentwin::input;

    InputActionRuntime runtime;
    std::string error;
    auto asset = make_asset();
    assert(runtime.set_asset(asset, {}, &error));
    assert(error.empty());
    const auto initial_resolution = runtime.binding_resolution_generation();
    assert(initial_resolution != 0);

    InputDeviceState state;
    state.begin_frame();
    state.set_window_focused(true);
    state.set_key(SenTwinKey::Space, true);
    state.set_key(SenTwinKey::D, true);
    state.set_key(SenTwinKey::W, true);
    state.set_key(SenTwinKey::LeftShift, true);
    state.set_mouse_button(SenTwinMouseButton::Right, true);
    state.set_mouse_window_position({400.0f, 300.0f});
    state.add_mouse_delta({0.25f, -0.5f});
    state.add_scroll_delta({0.0f, 2.0f});
    runtime.evaluate(state);
    assert(runtime.is_pressed("action.jump"));
    assert(runtime.was_pressed_this_frame("action.jump"));
    assert(runtime.value("action.jump")->state == InputActionRuntimeState::Performed);
    assert(runtime.read_float("action.throttle") == 0.5f);
    const InputVector2 diagonal{1.0f, 1.0f};
    assert(runtime.read_vector2("action.move") == diagonal);
    const InputVector2 look{0.25f, -0.5f};
    assert(runtime.read_vector2("action.look") == look);
    const InputVector2 pointer{400.0f, 300.0f};
    const InputVector2 scroll{0.0f, 2.0f};
    assert(runtime.read_vector2("action.pointer") == pointer);
    assert(runtime.read_vector2("action.scroll") == scroll);
    assert(runtime.is_pressed("action.aim"));
    assert(runtime.is_pressed("action.sprint"));
    assert(runtime.read_float("action.inverted") == -0.25f);

    state.begin_frame();
    runtime.evaluate(state);
    assert(runtime.is_pressed("action.jump"));
    assert(!runtime.was_pressed_this_frame("action.jump"));
    state.set_key(SenTwinKey::Space, false);
    runtime.evaluate(state);
    assert(runtime.was_released_this_frame("action.jump"));
    assert(runtime.value("action.jump")->state == InputActionRuntimeState::Canceled);

    // A second binding performs the same action.
    state.begin_frame();
    state.set_mouse_button(SenTwinMouseButton::Left, true);
    runtime.evaluate(state);
    assert(runtime.was_pressed_this_frame("action.jump"));

    assert(runtime.set_map_enabled("map.player", false));
    runtime.evaluate(state);
    assert(runtime.value("action.jump")->state == InputActionRuntimeState::Disabled);
    assert(!runtime.is_pressed("action.jump"));
    assert(runtime.set_map_enabled_by_name("Player", true));

    // Renaming display text preserves UUID lookup and reuses compiled bindings.
    auto renamed = asset;
    renamed.maps[0].name = "Player Controls";
    renamed.maps[0].actions[0].name = "Leap";
    assert(runtime.set_asset(renamed, {}, &error));
    assert(runtime.binding_resolution_generation() == initial_resolution);
    state.begin_frame();
    runtime.evaluate(state);
    assert(runtime.value("action.jump") != nullptr);
    assert(runtime.find_by_name("Leap", "map.player") != nullptr);

    auto invalid_path = asset;
    invalid_path.maps[0].actions[0].bindings[0].control_path = "<Gamepad>/south";
    assert(!runtime.set_asset(invalid_path, {}, &error));
    assert(error.find("Unsupported") != std::string::npos);
    // Failed replacement is transactional.
    assert(runtime.asset().uuid == renamed.uuid);

    auto duplicate_map = asset;
    duplicate_map.maps.push_back(duplicate_map.maps.front());
    assert(!runtime.set_asset(duplicate_map, {}, &error));
    auto duplicate_action = asset;
    duplicate_action.maps[0].actions.push_back(duplicate_action.maps[0].actions[0]);
    duplicate_action.maps[0].actions.back().name = "Other";
    assert(!runtime.set_asset(duplicate_action, {}, &error));
    auto duplicate_binding = asset;
    duplicate_binding.maps[0].actions[1].bindings[0].uuid =
        duplicate_binding.maps[0].actions[0].bindings[0].uuid;
    assert(!runtime.set_asset(duplicate_binding, {}, &error));

    InputActionRuntime no_keyboard;
    assert(no_keyboard.set_asset(asset, {false, true}, &error));
    state.set_mouse_button(SenTwinMouseButton::Left, false);
    no_keyboard.evaluate(state);
    assert(!no_keyboard.is_pressed("action.jump"));
    assert(no_keyboard.value("action.throttle")->state == InputActionRuntimeState::Waiting);
    // Mouse remains a matching device even when Keyboard is absent.
    state.begin_frame();
    state.set_mouse_button(SenTwinMouseButton::Left, true);
    no_keyboard.evaluate(state);
    assert(no_keyboard.is_pressed("action.jump"));

    // Large assets resolve once. Repeated host frames reuse both compiled
    // binding metadata and Snapshot storage without rebuilding paths.
    InputActionAsset large{"asset.large", "Large", {}};
    InputActionMapDefinition large_map;
    large_map.uuid = "map.large"; large_map.name = "Gameplay";
    large_map.actions.reserve(1000);
    for (int index = 0; index < 1000; ++index) {
        InputActionDefinition action;
        action.uuid = "large.action." + std::to_string(index);
        action.name = "Action" + std::to_string(index);
        action.value_type = InputValueType::Button;
        action.expected_control_type = InputExpectedControlType::Button;
        action.bindings.push_back(binding(
            "large.binding." + std::to_string(index), "<Keyboard>/space"));
        large_map.actions.push_back(std::move(action));
    }
    large.maps.push_back(std::move(large_map));
    InputActionRuntime large_runtime;
    assert(large_runtime.set_asset(std::move(large), {}, &error));
    assert(large_runtime.action_count() == 1000);
    assert(large_runtime.resolved_binding_count() == 1000);
    InputActionSnapshot large_snapshot;
    large_runtime.evaluate(state);
    build_input_action_snapshot_into(large_snapshot, "project.large", 1, 1,
        1, 1, large_runtime, true);
    const auto* snapshot_storage = large_snapshot.actions.data();
    const auto snapshot_capacity = large_snapshot.actions.capacity();
    const auto resolution = large_runtime.binding_resolution_generation();
    for (std::uint64_t frame = 2; frame < 200; ++frame) {
        large_runtime.evaluate(state);
        build_input_action_snapshot_into(large_snapshot, "project.large", 1, 1,
            frame, 1, large_runtime, true);
        assert(large_snapshot.actions.data() == snapshot_storage);
        assert(large_snapshot.actions.capacity() == snapshot_capacity);
        assert(large_runtime.binding_resolution_generation() == resolution);
    }
    assert(large_snapshot.actions.size() == 1000);

    std::cout << "Input Action tests passed\n";
    return 0;
}
