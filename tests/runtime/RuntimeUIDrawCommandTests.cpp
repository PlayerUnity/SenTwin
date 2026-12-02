#include "../../src/runtime/ui/UIDrawCommand.h"
#include "../../src/rhi/vulkan/ui/RuntimeUIRenderPass.h"

#include <iostream>
#include <limits>

using namespace sentwin::runtime::ui;

namespace {
bool check(bool value, const char* message) {
    if (!value) std::cerr << "FAILED: " << message << '\n';
    return value;
}
UiLayoutEntry entry(const char* id, const char* canvas,
    int sort, std::uint64_t paint) {
    return {GameObjectId::from_string(id), GameObjectId::from_string(canvas),
        {{20.0f, 20.0f}, {100.0f, 50.0f}},
        {{20.0f, 20.0f}, {100.0f, 50.0f}}, sort, paint, 1};
}
} // namespace

int main() {
    bool passed = true;
    const std::vector<UiLayoutEntry> layout{
        entry("canvas-low", "canvas-low", -2, 0),
        entry("child-a", "canvas-low", -2, 1),
        entry("child-b", "canvas-low", -2, 2),
        entry("canvas-high", "canvas-high", 5, 3)};
    std::vector<UiSolidRectVisual> visuals{
        {GameObjectId::from_string("canvas-high"), {1, 0, 0, 1}, 0},
        {GameObjectId::from_string("child-a"), {0, 1, 0, 1}, 2},
        {GameObjectId::from_string("child-b"), {0, 0, 1, 1}, 0},
        {GameObjectId::from_string("child-a"), {1, 1, 0, 0.5f}, -1},
        {GameObjectId::from_string("missing"), {1, 1, 1, 1}, 0}};
    visuals[1].texture_ref.uuid = "texture:ui-command";
    visuals[1].maintain_aspect = false;
    auto commands = build_ui_draw_commands(layout, visuals);
    passed &= check(commands.size() == 4 &&
        commands[0].game_object_id == GameObjectId::from_string("child-a") &&
        commands[0].control_order == -1 &&
        commands[1].control_order == 2 &&
        commands[1].texture_ref.uuid == "texture:ui-command" &&
        !commands[1].maintain_aspect &&
        commands[2].game_object_id == GameObjectId::from_string("child-b") &&
        commands[3].game_object_id == GameObjectId::from_string("canvas-high"),
        "Canvas/hierarchy/control draw order was not stable");
    passed &= check(build_ui_draw_commands({}, visuals).empty() &&
        build_ui_draw_commands(layout, {}).empty(),
        "Empty layout or visuals generated a draw command");
    visuals[1].color.a = std::numeric_limits<float>::quiet_NaN();
    visuals[2].color.a = 0.0f;
    commands = build_ui_draw_commands(layout, visuals);
    passed &= check(commands.size() == 2,
        "Invalid or fully transparent UI visuals were submitted");
    auto zero_clip = layout;
    zero_clip[1].clip_rect.size.x = 0.0f;
    commands = build_ui_draw_commands(zero_clip, visuals);
    passed &= check(commands.size() == 1,
        "Zero clip Rect produced a draw command");
    zero_clip[1].clip_rect.size.x =
        std::numeric_limits<float>::quiet_NaN();
    commands = build_ui_draw_commands(zero_clip, visuals);
    passed &= check(commands.size() == 1,
        "Non-finite clip Rect produced a draw command");
    sentwin::rhi::vulkan::RuntimeUIRenderPass pass;
    pass.cleanup();
    pass.cleanup();
    std::string error;
    passed &= check(!pass.ready() &&
        !pass.initialize(VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, {}, &error) &&
        !error.empty() && !pass.ready(),
        "Invalid GPU initialization changed UI pass lifecycle state");
    VulkanOffscreenRenderTarget empty_target;
    passed &= check(pass.record(VK_NULL_HANDLE, empty_target, {}) == 0,
        "Empty or unavailable UI pass attempted a draw");
    return passed ? 0 : 1;
}
