#pragma once

#include <algorithm>
#include <cmath>

namespace sentwin::editor {

struct ViewportImageLayout {
    float width = 0, height = 0, offset_x = 0, offset_y = 0;
};

// Presentation and input use this same rectangle while the next frame adopts
// the requested panel extent. Never stretch an old camera projection.
inline ViewportImageLayout fit_viewport_image(
    float available_width, float available_height,
    float texture_width, float texture_height) {
    if (!std::isfinite(available_width) || !std::isfinite(available_height) ||
        available_width <= 1 || available_height <= 1) return {};
    if (!std::isfinite(texture_width) || !std::isfinite(texture_height) ||
        texture_width <= 0 || texture_height <= 0)
        return {available_width, available_height, 0, 0};
    const float scale = std::min(available_width / texture_width,
                                 available_height / texture_height);
    const float width = texture_width * scale;
    const float height = texture_height * scale;
    return {width, height, (available_width - width) * .5f,
                           (available_height - height) * .5f};
}

} // namespace sentwin::editor
