#pragma once
#include "../scene/LocalLightRenderData.h"
#include "../math/CoordinateQuery.h"
#include <span>

namespace sentwin::editor {
// Selected-object-only ImDrawList overlay, like the existing physics debug
// overlay. No input widgets, hit regions, cached Scene pointers or GPU resources.
void draw_local_light_gizmo(std::span<const scene::LocalLightRenderData> lights,
    const GameObjectId& selected, const math::CameraProjectionView& camera, const math::ScreenViewportRect& image);
}
