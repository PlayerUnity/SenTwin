#pragma once

#include <cmath>

namespace sentwin::math {

// Linear sRGB primaries/D65. Alpha and data channels never use these functions.
// Extended finite author values are not clamped or rewritten by conversion.
inline float srgb_to_linear(float value) {
    return value <= 0.04045f ? value / 12.92f
        : std::pow((value + 0.055f) / 1.055f, 2.4f);
}

inline float linear_to_srgb(float value) {
    return value <= 0.0031308f ? value * 12.92f
        : 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
}

} // namespace sentwin::math
