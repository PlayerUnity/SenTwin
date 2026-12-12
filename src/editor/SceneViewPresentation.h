#pragma once

#include "../assets/core/AssetBounds.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace sentwin::editor::scene_view {
enum class FocusDistance { Close, Wide };

struct FocusTarget {
    Aabb bounds;
    FocusDistance distance = FocusDistance::Close;
};

inline bool intersect_ray_aabb(const glm::vec3& origin, const glm::vec3& direction,
    const Aabb& bounds, float& distance) {
    if (!bounds.valid()) return false;
    float near_distance = 0.0f;
    float far_distance = std::numeric_limits<float>::max();
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) < 1.0e-7f) {
            if (origin[axis] < bounds.min[axis] || origin[axis] > bounds.max[axis]) return false;
            continue;
        }
        const float inverse_direction = 1.0f / direction[axis];
        float first = (bounds.min[axis] - origin[axis]) * inverse_direction;
        float second = (bounds.max[axis] - origin[axis]) * inverse_direction;
        if (first > second) std::swap(first, second);
        near_distance = std::max(near_distance, first);
        far_distance = std::min(far_distance, second);
        if (near_distance > far_distance) return false;
    }
    distance = near_distance;
    return far_distance >= 0.0f;
}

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
