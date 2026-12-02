#pragma once

#include <glm/glm.hpp>
#include <cmath>
#include "LocalShadowSettings.h"

namespace sentwin::scene {

// Linear RGB and relative (non-photometric) intensity. Range is in world units,
// independent of Transform scale. Active and pose belong to the GameObject.
struct PointLightData {
    glm::vec3 color{1.0f};
    float intensity = 1.0f;
    float range = 10.0f;
    LocalShadowSettings shadow;
    bool operator==(const PointLightData&) const = default;
};

struct SpotLightData {
    glm::vec3 color{1.0f};
    float intensity = 1.0f;
    float range = 10.0f;
    float inner_spot_angle = 20.0f;
    float outer_spot_angle = 30.0f;
    LocalShadowSettings shadow{false,1.f,.001f,.02f,1024};
    bool operator==(const SpotLightData&) const = default;
};

inline bool valid_local_light(const PointLightData& data) noexcept {
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(data.color[i]) || data.color[i] < 0.0f || data.color[i] > 1.0f)
            return false;
    return std::isfinite(data.intensity) && data.intensity >= 0.0f && data.intensity <= 10000.0f &&
        std::isfinite(data.range) && data.range >= 0.001f && data.range <= 100000.0f && valid_local_shadow(data.shadow);
}

inline bool valid_local_light(const SpotLightData& data) noexcept {
    return valid_local_light(PointLightData{data.color, data.intensity, data.range, data.shadow}) &&
        std::isfinite(data.inner_spot_angle) && std::isfinite(data.outer_spot_angle) &&
        data.inner_spot_angle >= 0.0f && data.inner_spot_angle <= data.outer_spot_angle &&
        data.outer_spot_angle >= 0.1f && data.outer_spot_angle <= 175.0f;
}

// Equal full cone angles describe a hard edge. Consumers must not divide by
// cos(inner/2)-cos(outer/2) in this case. No lighting is evaluated here.
inline bool hard_spot_edge(const SpotLightData& data) noexcept {
    return data.inner_spot_angle == data.outer_spot_angle;
}

} // namespace sentwin::scene
