#include "../../src/runtime/ui/UIHitTester.h"

#include <iostream>
#include <limits>
#include <vector>

using namespace sentwin::runtime::ui;
using namespace sentwin::input;

namespace {
bool check(bool value, const char* message) {
    if (!value) std::cerr << "FAILED: " << message << '\n';
    return value;
}

UiLayoutEntry entry(const char* id, const char* canvas,
    std::int32_t sort, std::uint64_t paint,
    UiCalculatedRect screen = {{0.0f, 0.0f}, {100.0f, 100.0f}},
    UiCalculatedRect clip = {{0.0f, 0.0f}, {100.0f, 100.0f}}) {
    return {GameObjectId::from_string(id), GameObjectId::from_string(canvas),
        screen, clip, sort, paint, 1};
}

UiSolidRectVisual visual(const char* id, bool raycast = true,
    bool active = true) {
    UiSolidRectVisual result;
    result.game_object_id = GameObjectId::from_string(id);
    result.raycast_target = raycast;
    result.active = active;
    return result;
}
} // namespace

int main() {
    bool passed = true;
    for (const float angle : {0.f,90.f,37.f}) {
        UIDrawCommand rotated; rotated.game_object_id=GameObjectId::from_string("rotated");
        rotated.screen_rect={{60,80},{80,40}}; rotated.transform=ui_rotation(angle,{100,100});
        const auto corners=ui_corners(rotated.screen_rect,rotated.transform);
        rotated.clip_polygon.assign(corners.begin(),corners.end()); rotated.clip_rect=ui_polygon_bounds(corners);
        const std::array list{rotated};
        passed &= check(UIHitTester::hit_test(list,{100,100},{200,200})==rotated.game_object_id,"Rotated center not hittable");
        const auto inside=rotated.transform.apply({65,85});
        passed &= check(UIHitTester::hit_test(list,inside,{200,200})==rotated.game_object_id,"Rotated interior not hittable");
        const auto outside=rotated.transform.apply({55,85});
        passed &= check(!UIHitTester::hit_test(list,outside,{200,200}).valid(),"Rotation AABB produced false hit");
    }
    // The later canvas wins; within a canvas, the later paint/control order
    // wins. A future Button visual uses the same command and hit path.
    const std::vector<UiLayoutEntry> layout{
        entry("image-back", "canvas-low", 0, 1),
        entry("image-front", "canvas-low", 0, 2),
        entry("button-front", "canvas-high", 5, 0)};
    std::vector<UiSolidRectVisual> visuals{
        visual("image-back"), visual("image-front"),
        visual("button-front")};
    auto commands = build_ui_draw_commands(layout, visuals);
    passed &= check(UIHitTester::hit_test(commands, {20, 20}, {100, 100}) ==
        GameObjectId::from_string("button-front"),
        "Higher Canvas did not win the overlapping hit");
    visuals[2].raycast_target = false;
    commands = build_ui_draw_commands(layout, visuals);
    passed &= check(commands.size() == 3 &&
        UIHitTester::hit_test(commands, {20, 20}, {100, 100}) ==
            GameObjectId::from_string("image-front"),
        "Non-raycast visual blocked the Image beneath it");
    visuals[1].active = false;
    commands = build_ui_draw_commands(layout, visuals);
    passed &= check(commands.size() == 2 &&
        UIHitTester::hit_test(commands, {20, 20}, {100, 100}) ==
            GameObjectId::from_string("image-back"),
        "Inactive Image remained drawable or hittable");

    const std::vector<UiLayoutEntry> clipped_layout{
        entry("parent", "canvas", 0, 1),
        entry("nested", "canvas", 0, 2,
            {{20, 20}, {80, 80}}, {{20, 20}, {30, 30}})};
    const std::vector<UiSolidRectVisual> clipped_visuals{
        visual("parent"), visual("nested")};
    commands = build_ui_draw_commands(clipped_layout, clipped_visuals);
    passed &= check(UIHitTester::hit_test(commands, {40, 40}, {100, 100}) ==
            GameObjectId::from_string("nested") &&
        UIHitTester::hit_test(commands, {60, 40}, {100, 100}) ==
            GameObjectId::from_string("parent") &&
        !UIHitTester::hit_test(commands, {100, 40}, {100, 100}).valid(),
        "Nested clip or half-open viewport bounds were ignored");
    passed &= check(!UIHitTester::hit_test(commands,
            {std::numeric_limits<float>::quiet_NaN(), 1}, {100, 100}).valid() &&
        !UIHitTester::hit_test(commands, {1, 1}, {0, 100}).valid(),
        "Invalid pointer or zero-sized Game View produced a hit");

    UiLayoutSceneSnapshot scene;
    scene.project_uuid = "project";
    scene.scene_identity = "scene";
    scene.scene_generation = 1;
    UiLayoutNodeSnapshot canvas;
    canvas.id = GameObjectId::from_string("scaled-canvas");
    canvas.canvas = UiCanvasData{};
    canvas.canvas->reference_resolution = {100, 100};
    UiLayoutNodeSnapshot child;
    child.id = GameObjectId::from_string("scaled-image");
    child.parent_id = canvas.id;
    child.rect = UiRectData{};
    child.rect->size_delta = {20, 20};
    scene.nodes = {canvas, child};
    UIRuntimeLayoutSystem layout_system;
    passed &= check(layout_system.update(scene, {200, 200}).status ==
        UiLayoutUpdateStatus::Ready, "Scaled Canvas layout failed");
    const std::vector<UiSolidRectVisual> scaled_visuals{visual("scaled-image")};
    commands = build_ui_draw_commands(layout_system.entries(), scaled_visuals);
    passed &= check(UIHitTester::hit_test(commands, {100, 100}, {200, 200}) ==
        child.id, "Hit testing did not use the scaled pixel Rect");
    passed &= check(layout_system.update(scene, {400, 400}).status ==
        UiLayoutUpdateStatus::Ready, "Resized Canvas layout failed");
    commands = build_ui_draw_commands(layout_system.entries(), scaled_visuals);
    passed &= check(!UIHitTester::hit_test(commands, {100, 100}, {400, 400}).valid() &&
        UIHitTester::hit_test(commands, {200, 200}, {400, 400}) == child.id,
        "Resize retained stale hit coordinates");
    scene.nodes[1].active = false;
    layout_system.update(scene, {400, 400});
    commands = build_ui_draw_commands(layout_system.entries(), scaled_visuals);
    passed &= check(!UIHitTester::hit_test(commands, {200, 200}, {400, 400}).valid(),
        "Inactive child remained in the layout hit list");

    // The pointer comes from the platform state through InputRouter. Only a
    // fresh press with current Play/Input identity can produce a target.
    InputRouter router;
    InputDeviceState source;
    source.begin_frame();
    source.set_window_focused(true);
    source.set_mouse_game_view_position({40, 40});
    source.set_mouse_button(SenTwinMouseButton::Left, true);
    InputRoutingFrameContext context;
    context.play_active = true;
    context.game_view_visible = true;
    context.game_view_size_valid = true;
    context.game_view_focused = true;
    context.play_session_generation = 9;
    commands = build_ui_draw_commands(clipped_layout, clipped_visuals);
    const auto press = [&] {
        const auto& frame = router.route_frame(source, context);
        return UIHitTester::hit_test_press(commands, {100, 100}, frame,
            router.input_generation(), context.play_session_generation);
    };
    passed &= check(press() == GameObjectId::from_string("nested"),
        "Routed Game View press did not hit the top visual");
    source.begin_frame();
    passed &= check(!press().valid(), "Held mouse button repeated the click");
    source.set_mouse_button(SenTwinMouseButton::Left, false);
    source.begin_frame();
    source.set_mouse_button(SenTwinMouseButton::Left, true);
    context.scene_view_visible = true;
    context.scene_camera_captured = true;
    passed &= check(!press().valid(), "Scene camera capture leaked a UI click");
    context.scene_camera_captured = false;
    context.scene_view_visible = false;
    context.game_view_focused = false;
    context.cursor_locked = true;
    passed &= check(!press().valid(),
        "Locked cursor without Game View focus leaked a UI click");
    context.game_view_focused = true;
    context.cursor_locked = false;
    context.game_view_visible = false;
    passed &= check(!press().valid(), "Hidden Game View accepted a click");
    context.game_view_visible = true;
    context.game_view_size_valid = false;
    passed &= check(!press().valid(), "Zero-sized Game View accepted a click");
    context.game_view_size_valid = true;
    context.play_active = false;
    passed &= check(!press().valid(), "Stopped Play accepted a UI click");
    context.play_active = true;
    const auto old_frame = router.route_frame(source, context);
    router.invalidate_runtime(RuntimeInputInvalidationReason::SceneChanged);
    passed &= check(!UIHitTester::hit_test_press(commands, {100, 100}, old_frame,
        router.input_generation(), context.play_session_generation).valid(),
        "Old Input Generation produced a hit after Scene switch");

    return passed ? 0 : 1;
}
