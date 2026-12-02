#pragma once

#include <cstdint>

namespace sentwin::rhi::vulkan {

enum class ViewRenderMode : uint8_t {
    SceneOnly,
    GameOnly,
    DualView,
    HiddenView,
};

constexpr ViewRenderMode classify_view_render_mode(
    bool scene_required,
    bool game_required) {
    if (scene_required && game_required)
        return ViewRenderMode::DualView;
    if (scene_required) return ViewRenderMode::SceneOnly;
    if (game_required) return ViewRenderMode::GameOnly;
    return ViewRenderMode::HiddenView;
}

} // namespace sentwin::rhi::vulkan
