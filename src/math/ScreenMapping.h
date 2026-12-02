#pragma once

#include "QueryResult.h"
#include <glm/vec2.hpp>

namespace sentwin::math {

struct ViewportPoint { glm::vec2 value; };
struct ScreenPoint { glm::vec2 pixels; };

// Actual image rect in output-surface pixels, not the whole window/Dock rect.
// Screen/Viewport origin is top-left, +X right, +Y down. No implicit DPI factor.
struct ScreenViewportRect { glm::vec2 min_pixels, size_pixels; };
struct ViewportMapping { ViewportPoint point; bool inside_image = false; };

// Finite points outside the image are extrapolated, not clamped or rejected.
// UI/Picking callers retain their own containment policy before dispatching input.
QueryResult<ViewportMapping> screen_to_viewport(const ScreenViewportRect&, ScreenPoint);
QueryResult<ScreenPoint> viewport_to_screen(const ScreenViewportRect&, ViewportPoint);

} // namespace sentwin::math
