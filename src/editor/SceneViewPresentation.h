#pragma once

#include <algorithm>
#include <cmath>

namespace sentwin::editor::scene_view {
// Captured from the user's 1280x654 dock work area on 2026-10-19.
// Inspector is full height; Project spans Hierarchy + Scene underneath.
inline constexpr float inspector_fraction = 369.0f / 1280.0f;
inline constexpr float project_fraction = 351.0f / 654.0f;
inline constexpr float hierarchy_fraction = 333.0f / 910.0f;
inline constexpr float default_fly_speed = 2.5f;
inline float adjusted_fly_speed(float current, float wheel) {
    if (!std::isfinite(current)) current = default_fly_speed;
    if (!std::isfinite(wheel)) wheel = 0;
    return std::clamp(current * std::pow(1.18f, std::clamp(wheel, -100.f, 100.f)), 0.1f, 80.f);
}
inline float speed_multiplier(float speed) { return speed / default_fly_speed; }
} // namespace sentwin::editor::scene_view
