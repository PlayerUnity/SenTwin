#pragma once
#include <cmath>
#include <cstdint>

namespace sentwin::scene {
struct LocalShadowSettings {
    bool cast_shadows = false;
    float strength = 1.f;
    float depth_bias = .001f; // receiver projected Vulkan ZO depth
    float normal_bias = .02f; // world units
    std::uint32_t resolution = 512;
    bool operator==(const LocalShadowSettings&) const = default;
};
inline bool valid_local_shadow(const LocalShadowSettings& s) noexcept {
    return std::isfinite(s.strength) && s.strength >= 0 && s.strength <= 1 &&
        std::isfinite(s.depth_bias) && s.depth_bias >= 0 && s.depth_bias <= .05f &&
        std::isfinite(s.normal_bias) && s.normal_bias >= 0 && s.normal_bias <= 1 &&
        (s.resolution == 256 || s.resolution == 512 || s.resolution == 1024);
}
inline LocalShadowSettings merge_local_shadow_overrides(LocalShadowSettings updated,
    const LocalShadowSettings& now,const LocalShadowSettings& baseline) {
    if(now.cast_shadows!=baseline.cast_shadows)updated.cast_shadows=now.cast_shadows;
    if(now.strength!=baseline.strength)updated.strength=now.strength;
    if(now.depth_bias!=baseline.depth_bias)updated.depth_bias=now.depth_bias;
    if(now.normal_bias!=baseline.normal_bias)updated.normal_bias=now.normal_bias;
    if(now.resolution!=baseline.resolution)updated.resolution=now.resolution;
    return updated;
}
}
