#include "DirectionalShadowViewBuilder.h"

#include "DirectionalLightComponent.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace sentwin::scene {
namespace {

bool finite(const glm::vec3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) &&
        std::isfinite(value.z);
}

bool finite(const glm::mat4& value) {
    for (glm::length_t column = 0; column < 4; ++column)
        for (glm::length_t row = 0; row < 4; ++row)
            if (!std::isfinite(value[column][row])) return false;
    return true;
}

std::array<glm::vec3, 8> camera_corners(
    const SceneCameraRenderData& camera, float aspect, float far_plane) {
    const glm::vec3 forward = glm::normalize(
        camera.transform.rotation * glm::vec3(0.0f, 0.0f, -1.0f));
    const glm::vec3 right = glm::normalize(
        camera.transform.rotation * glm::vec3(1.0f, 0.0f, 0.0f));
    const glm::vec3 up = glm::normalize(
        camera.transform.rotation * glm::vec3(0.0f, 1.0f, 0.0f));
    const float near_plane = camera.near_plane;
    const float tangent = std::tan(glm::radians(
        camera.field_of_view_degrees) * 0.5f);
    const float near_height = tangent * near_plane;
    const float near_width = near_height * aspect;
    const float far_height = tangent * far_plane;
    const float far_width = far_height * aspect;
    const glm::vec3 near_center = camera.transform.position + forward * near_plane;
    const glm::vec3 far_center = camera.transform.position + forward * far_plane;
    return {{
        near_center - right * near_width - up * near_height,
        near_center + right * near_width - up * near_height,
        near_center - right * near_width + up * near_height,
        near_center + right * near_width + up * near_height,
        far_center - right * far_width - up * far_height,
        far_center + right * far_width - up * far_height,
        far_center - right * far_width + up * far_height,
        far_center + right * far_width + up * far_height,
    }};
}

} // namespace

DirectionalShadowView DirectionalShadowViewBuilder::build(
    const DirectionalShadowViewBuildInput& input) noexcept {
    DirectionalShadowView result;
    if (!input.light.active || !input.light.game_object_id.valid() ||
        !input.camera.active || !input.camera.game_object_id.valid() ||
        input.viewport_width == 0 || input.viewport_height == 0 ||
        !std::isfinite(input.shadow_distance) || input.shadow_distance <= 0.0f ||
        !DirectionalLightComponent::valid_shadow_resolution(
            input.shadow_map_resolution) ||
        !std::isfinite(input.camera.field_of_view_degrees) ||
        input.camera.field_of_view_degrees <= 0.0f ||
        input.camera.field_of_view_degrees >= 179.0f ||
        !std::isfinite(input.camera.near_plane) ||
        !std::isfinite(input.camera.far_plane) ||
        input.camera.near_plane <= 0.0f ||
        input.camera.far_plane <= input.camera.near_plane ||
        !finite(input.camera.transform.position)) return result;

    const float far_plane = std::min(
        input.camera.far_plane, input.shadow_distance);
    if (far_plane <= input.camera.near_plane) return result;
    const float aspect = static_cast<float>(input.viewport_width) /
        static_cast<float>(input.viewport_height);
    const auto corners = camera_corners(input.camera, aspect, far_plane);
    std::optional<std::array<glm::vec3, 8>> additional_corners;
    Aabb coverage;
    for (const glm::vec3& corner : corners) {
        if (!finite(corner)) return result;
        coverage.expand(corner);
    }
    if (input.additional_camera.has_value()) {
        const SceneCameraRenderData& additional = *input.additional_camera;
        if (additional.active && additional.game_object_id.valid() &&
            std::isfinite(additional.field_of_view_degrees) &&
            additional.field_of_view_degrees > 0.0f &&
            additional.field_of_view_degrees < 179.0f &&
            std::isfinite(additional.near_plane) &&
            std::isfinite(additional.far_plane) &&
            additional.near_plane > 0.0f &&
            additional.far_plane > additional.near_plane &&
            finite(additional.transform.position)) {
            const float additional_far = std::min(
                additional.far_plane, input.shadow_distance);
            if (additional_far > additional.near_plane) {
                const float additional_aspect = std::isfinite(input.additional_camera_aspect) &&
                    input.additional_camera_aspect > 0.0f ? input.additional_camera_aspect : aspect;
                additional_corners = camera_corners(additional, additional_aspect, additional_far);
                for (const glm::vec3& corner : *additional_corners) {
                    if (!finite(corner)) return result;
                    coverage.expand(corner);
                }
            }
        }
    }

    // A valid caster bound tightens the world coverage only when it overlaps
    // the camera slice. Invalid or disjoint bounds cannot disable shadows.
    bool clipped_coverage = false;
    if (input.caster_bounds.valid()) {
        Aabb intersection(
            glm::max(coverage.min, input.caster_bounds.min),
            glm::min(coverage.max, input.caster_bounds.max));
        if (intersection.valid()) {
            coverage = intersection;
            clipped_coverage = true;
        }
    }
    const glm::vec3 coverage_size = coverage.size();
    if (!coverage.valid() || !finite(coverage_size) ||
        std::max({coverage_size.x, coverage_size.y, coverage_size.z}) <= 1.0e-5f)
        return result;

    glm::vec3 light_direction = input.light.transform.rotation *
        glm::vec3(0.0f, 0.0f, -1.0f);
    const float direction_length = glm::length(light_direction);
    if (!finite(light_direction) || direction_length <= 1.0e-6f) return result;
    light_direction /= direction_length;
    glm::vec3 up(0.0f, 1.0f, 0.0f);
    if (std::abs(glm::dot(light_direction, up)) > 0.99f)
        up = glm::vec3(1.0f, 0.0f, 0.0f);

    glm::vec3 center = coverage.center();
    const float radius = std::max(glm::length(coverage.extent()), 1.0f);
    glm::vec3 eye = center - light_direction * (radius * 2.0f + 1.0f);
    glm::mat4 view = glm::lookAtRH(eye, center, up);

    Aabb light_space;
    const std::array<glm::vec3, 8> coverage_corners{{
        {coverage.min.x, coverage.min.y, coverage.min.z},
        {coverage.max.x, coverage.min.y, coverage.min.z},
        {coverage.min.x, coverage.max.y, coverage.min.z},
        {coverage.max.x, coverage.max.y, coverage.min.z},
        {coverage.min.x, coverage.min.y, coverage.max.z},
        {coverage.max.x, coverage.min.y, coverage.max.z},
        {coverage.min.x, coverage.max.y, coverage.max.z},
        {coverage.max.x, coverage.max.y, coverage.max.z},
    }};
    const auto light_space_bounds = [&](const glm::mat4& light_view) {
        Aabb bounds;
        const auto include = [&](const auto& points) {
            for (const auto& point : points)
                bounds.expand(glm::vec3(light_view * glm::vec4(point, 1.0f)));
        };
        if (clipped_coverage) include(coverage_corners);
        else {
            include(corners);
            if (additional_corners) include(*additional_corners);
        }
        return bounds;
    };
    light_space = light_space_bounds(view);

    glm::vec2 extent = glm::vec2(light_space.size()) * 0.5f;
    extent = glm::max(extent, glm::vec2(0.01f));
    // Keep a texel for filtering and half a texel for projection snapping.
    const float resolution = static_cast<float>(input.shadow_map_resolution);
    extent *= resolution / (resolution - 3.0f);
    result.texel_world_size = (extent * 2.0f) /
        resolution;
    const glm::vec3 light_right = glm::normalize(glm::cross(light_direction, up));
    const glm::vec3 light_up = glm::normalize(glm::cross(light_right, light_direction));
    const float center_right = glm::dot(center, light_right);
    const float center_up = glm::dot(center, light_up);
    center += light_right *
        (std::round(center_right / result.texel_world_size.x) *
             result.texel_world_size.x - center_right);
    center += light_up *
        (std::round(center_up / result.texel_world_size.y) *
             result.texel_world_size.y - center_up);
    eye = center - light_direction * (radius * 2.0f + 1.0f);
    view = glm::lookAtRH(eye, center, up);
    light_space = light_space_bounds(view);
    glm::vec2 snapped_center = glm::vec2(light_space.center());
    snapped_center.x = std::round(snapped_center.x / result.texel_world_size.x) *
        result.texel_world_size.x;
    snapped_center.y = std::round(snapped_center.y / result.texel_world_size.y) *
        result.texel_world_size.y;

    const float near_plane = std::max(0.01f, -light_space.max.z - radius);
    const float depth_far = std::max(near_plane + 0.01f,
        -light_space.min.z + radius);
    glm::mat4 projection = glm::orthoRH_ZO(
        snapped_center.x - extent.x, snapped_center.x + extent.x,
        snapped_center.y - extent.y, snapped_center.y + extent.y,
        near_plane, depth_far);
    projection[1][1] *= -1.0f; // SenTwin Vulkan projection convention.
    projection[3][1] *= -1.0f;
    const glm::mat4 view_projection = projection * view;
    glm::mat4 texture_bias(1.0f);
    texture_bias[0][0] = 0.5f;
    texture_bias[1][1] = 0.5f;
    texture_bias[3][0] = 0.5f;
    texture_bias[3][1] = 0.5f;

    if (!finite(view) || !finite(projection) || !finite(view_projection))
        return result;
    result.light_view = view;
    result.light_projection = projection;
    result.light_view_projection = view_projection;
    result.world_to_shadow = texture_bias * view_projection;
    result.light_frustum = Frustum::from_view_projection(view_projection);
    result.coverage_bounds = coverage;
    result.valid = finite(result.world_to_shadow) &&
        std::isfinite(result.texel_world_size.x) &&
        std::isfinite(result.texel_world_size.y);
    return result;
}

} // namespace sentwin::scene
