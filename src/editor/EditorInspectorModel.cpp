#include "EditorInspectorModel.h"

#include "../scene/CameraComponent.h"
#include "../scene/DirectionalLightComponent.h"

#include <cmath>

namespace sentwin::editor {
namespace {

constexpr float kEpsilon = 1.0e-6f;

bool different(float lhs, float rhs) {
    return std::abs(lhs - rhs) > kEpsilon;
}

} // namespace

CameraDrawerData camera_drawer_data(const CameraComponent& component) {
    return {
        component.field_of_view_degrees(),
        component.near_plane(),
        component.far_plane()};
}

bool apply_camera_drawer_data(
    CameraComponent& component,
    const CameraDrawerData& data) {
    const CameraDrawerData before = camera_drawer_data(component);
    component.set_field_of_view_degrees(data.field_of_view_degrees);
    component.set_near_plane(data.near_plane);
    component.set_far_plane(data.far_plane);
    const CameraDrawerData after = camera_drawer_data(component);
    return different(before.field_of_view_degrees,
                     after.field_of_view_degrees) ||
        different(before.near_plane, after.near_plane) ||
        different(before.far_plane, after.far_plane);
}

DirectionalLightDrawerData directional_light_drawer_data(
    const DirectionalLightComponent& component) {
    return {component.color(), component.intensity(), component.cast_shadows(),
        component.shadow_strength(), component.shadow_bias(),
        component.shadow_normal_bias(), component.shadow_distance(),
        component.shadow_resolution()};
}

bool apply_directional_light_drawer_data(
    DirectionalLightComponent& component,
    const DirectionalLightDrawerData& data) {
    const DirectionalLightDrawerData before =
        directional_light_drawer_data(component);
    component.set_color(data.color);
    component.set_intensity(data.intensity);
    component.set_cast_shadows(data.cast_shadows);
    component.set_shadow_strength(data.shadow_strength);
    component.set_shadow_bias(data.shadow_bias);
    component.set_shadow_normal_bias(data.shadow_normal_bias);
    component.set_shadow_distance(data.shadow_distance);
    component.set_shadow_resolution(data.shadow_resolution);
    const DirectionalLightDrawerData after =
        directional_light_drawer_data(component);
    return glm::any(glm::greaterThan(
               glm::abs(before.color - after.color),
               glm::vec3(kEpsilon))) ||
        different(before.intensity, after.intensity) ||
        before.cast_shadows != after.cast_shadows ||
        different(before.shadow_strength, after.shadow_strength) ||
        different(before.shadow_bias, after.shadow_bias) ||
        different(before.shadow_normal_bias, after.shadow_normal_bias) ||
        different(before.shadow_distance, after.shadow_distance) ||
        before.shadow_resolution != after.shadow_resolution;
}

InspectorAssetState inspector_asset_state(
    const std::string& referenced_uuid,
    const std::string& resolved_uuid,
    bool loading) {
    if (referenced_uuid.empty()) return InspectorAssetState::None;
    if (loading) return InspectorAssetState::Loading;
    return referenced_uuid == resolved_uuid
        ? InspectorAssetState::Resolved
        : InspectorAssetState::Missing;
}

} // namespace sentwin::editor
