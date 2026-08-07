#include "EditorInspectorModel.h"

#include "../scene/CameraComponent.h"
#include "../scene/DirectionalLightComponent.h"

#include <cmath>

namespace nexus::editor {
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
    return {component.color(), component.intensity()};
}

bool apply_directional_light_drawer_data(
    DirectionalLightComponent& component,
    const DirectionalLightDrawerData& data) {
    const DirectionalLightDrawerData before =
        directional_light_drawer_data(component);
    component.set_color(data.color);
    component.set_intensity(data.intensity);
    const DirectionalLightDrawerData after =
        directional_light_drawer_data(component);
    return glm::any(glm::greaterThan(
               glm::abs(before.color - after.color),
               glm::vec3(kEpsilon))) ||
        different(before.intensity, after.intensity);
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

} // namespace nexus::editor
