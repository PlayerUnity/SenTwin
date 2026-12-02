#include "DirectionalShadowMaterial.h"

#include <cmath>

namespace sentwin::scene {

DirectionalShadowUniform build_directional_shadow_uniform(
    const DirectionalShadowView& view,
    const SceneDirectionalLightRenderData& light,
    const glm::vec3& light_direction,
    bool descriptor_ready,
    bool hardware_compare) noexcept {
    DirectionalShadowUniform result;
    result.world_to_shadow = view.world_to_shadow;
    result.light_direction = glm::vec4(light_direction, 0.0f);
    result.parameters = glm::vec4(
        light.shadow_strength, light.shadow_bias, light.shadow_normal_bias,
        light.shadow_resolution > 0
            ? 1.0f / static_cast<float>(light.shadow_resolution) : 0.0f);
    const bool enabled = view.valid && light.active && light.cast_shadows &&
        light.game_object_id.valid() && descriptor_ready;
    result.state = glm::vec4(
        light.shadow_distance, enabled ? 1.0f : 0.0f,
        hardware_compare ? 1.0f : 0.0f,
        descriptor_ready ? 1.0f : 0.0f);
    return result;
}

bool project_directional_shadow_coordinate(
    const DirectionalShadowUniform& uniform,
    const glm::vec3& world_position,
    glm::vec3& shadow_coordinate) noexcept {
    if (!uniform.enabled()) return false;
    const glm::vec4 coordinate = uniform.world_to_shadow *
        glm::vec4(world_position, 1.0f);
    if (!std::isfinite(coordinate.w) || std::abs(coordinate.w) < 1.0e-7f)
        return false;
    shadow_coordinate = glm::vec3(coordinate) / coordinate.w;
    return std::isfinite(shadow_coordinate.x) &&
        std::isfinite(shadow_coordinate.y) &&
        std::isfinite(shadow_coordinate.z) &&
        shadow_coordinate.x >= 0.0f && shadow_coordinate.x <= 1.0f &&
        shadow_coordinate.y >= 0.0f && shadow_coordinate.y <= 1.0f &&
        shadow_coordinate.z >= 0.0f && shadow_coordinate.z <= 1.0f;
}

} // namespace sentwin::scene
