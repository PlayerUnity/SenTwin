#pragma once

#include <glm/glm.hpp>
#include <cstdint>

#include <string>

class CameraComponent;
class DirectionalLightComponent;

namespace sentwin::editor {

struct CameraDrawerData {
    float field_of_view_degrees = 45.0f;
    float near_plane = 0.1f;
    float far_plane = 10000.0f;
};

struct DirectionalLightDrawerData {
    glm::vec3 color{1.0f};
    float intensity = 1.0f;
    bool cast_shadows = true;
    float shadow_strength = 1.0f;
    float shadow_bias = 0.001f;
    float shadow_normal_bias = 0.02f;
    float shadow_distance = 100.0f;
    std::uint32_t shadow_resolution = 2048;
};

enum class InspectorAssetState {
    None,
    Loading,
    Resolved,
    Missing,
};

CameraDrawerData camera_drawer_data(const CameraComponent& component);
bool apply_camera_drawer_data(
    CameraComponent& component,
    const CameraDrawerData& data);

DirectionalLightDrawerData directional_light_drawer_data(
    const DirectionalLightComponent& component);
bool apply_directional_light_drawer_data(
    DirectionalLightComponent& component,
    const DirectionalLightDrawerData& data);

InspectorAssetState inspector_asset_state(
    const std::string& referenced_uuid,
    const std::string& resolved_uuid,
    bool loading = false);

} // namespace sentwin::editor
