#pragma once

#include "DirectionalShadowViewBuilder.h"

#include <glm/glm.hpp>

namespace sentwin::scene {

// std140-compatible data shared by Scene View and Game View. Packing the
// scalar settings into vec4 values keeps the C++/GLSL ABI explicit.
struct DirectionalShadowUniform {
    glm::mat4 world_to_shadow{1.0f};
    glm::vec4 light_direction{0.0f, -1.0f, 0.0f, 0.0f};
    // bias is normalized shadow-depth; normal bias is in world units.
    glm::vec4 parameters{0.0f}; // strength, depth bias, normal bias, texel size
    glm::vec4 state{0.0f};      // distance, enabled, hardware compare, ready

    bool enabled() const noexcept {
        return state.y >= 0.5f && state.w >= 0.5f;
    }
};

DirectionalShadowUniform build_directional_shadow_uniform(
    const DirectionalShadowView& view,
    const SceneDirectionalLightRenderData& light,
    const glm::vec3& light_direction,
    bool descriptor_ready,
    bool hardware_compare) noexcept;

struct DirectionalShadowMainPassStatistics {
    bool shadow_enabled = false;
    std::uint32_t pcf_samples_per_receiver = 0;
};

inline DirectionalShadowMainPassStatistics
directional_shadow_main_pass_statistics(
    const DirectionalShadowUniform& uniform) noexcept {
    return {uniform.enabled(), uniform.enabled() ? 9u : 0u};
}

// CPU-side mirror of the shader coordinate contract, used for validation and
// tests. false means the receiver is outside the map and must be fully lit.
bool project_directional_shadow_coordinate(
    const DirectionalShadowUniform& uniform,
    const glm::vec3& world_position,
    glm::vec3& shadow_coordinate) noexcept;

} // namespace sentwin::scene
