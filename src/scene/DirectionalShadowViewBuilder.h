#pragma once

#include "Frustum.h"
#include "SceneRenderData.h"

#include <cstdint>
#include <glm/glm.hpp>
#include <optional>

namespace sentwin::scene {

struct DirectionalShadowViewBuildInput {
    SceneDirectionalLightRenderData light;
    SceneCameraRenderData camera;
    std::optional<SceneCameraRenderData> additional_camera;
    Aabb caster_bounds = Aabb::invalid();
    std::uint32_t viewport_width = 0;
    std::uint32_t viewport_height = 0;
    float shadow_distance = 100.0f;
    std::uint32_t shadow_map_resolution = 2048;
    float additional_camera_aspect = 0.0f;
};

struct DirectionalShadowView {
    glm::mat4 light_view{1.0f};
    glm::mat4 light_projection{1.0f};
    glm::mat4 light_view_projection{1.0f};
    glm::mat4 world_to_shadow{1.0f};
    Frustum light_frustum{};
    Aabb coverage_bounds = Aabb::invalid();
    glm::vec2 texel_world_size{0.0f};
    bool valid = false;
};

class DirectionalShadowViewBuilder {
public:
    static DirectionalShadowView build(
        const DirectionalShadowViewBuildInput& input) noexcept;
};

} // namespace sentwin::scene
