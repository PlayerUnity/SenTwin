#include "../../src/editor/EditorInspectorModel.h"
#include "../../src/scene/CameraComponent.h"
#include "../../src/scene/DirectionalLightComponent.h"

#include <cmath>
#include <iostream>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

bool close(float lhs, float rhs) {
    return std::abs(lhs - rhs) < 1.0e-5f;
}

} // namespace

int main() {
    using namespace sentwin::editor;
    bool passed = true;

    CameraComponent camera;
    passed &= require(
        apply_camera_drawer_data(camera, {72.0f, 0.25f, 2500.0f}) &&
        close(camera.field_of_view_degrees(), 72.0f) &&
        close(camera.near_plane(), 0.25f) &&
        close(camera.far_plane(), 2500.0f),
        "Camera Drawer did not edit every serialized property");
    passed &= require(
        !apply_camera_drawer_data(camera, {72.0f, 0.25f, 2500.0f}),
        "Unchanged Camera Drawer data was reported as modified");

    DirectionalLightComponent light;
    passed &= require(
        apply_directional_light_drawer_data(
            light, {{0.25f, 0.5f, 0.75f}, 3.5f}) &&
        close(light.color().x, 0.25f) &&
        close(light.color().y, 0.5f) &&
        close(light.color().z, 0.75f) &&
        close(light.intensity(), 3.5f),
        "Light Drawer did not edit every serialized property");

    passed &= require(
        inspector_asset_state("model-uuid", "", false) ==
            InspectorAssetState::Missing &&
        inspector_asset_state("model-uuid", "", true) ==
            InspectorAssetState::Loading,
        "Missing Asset and loading states are not distinguished");
    passed &= require(
        inspector_asset_state("stable-uuid", "stable-uuid") ==
            InspectorAssetState::Resolved,
        "UUID resource binding did not survive a path-independent resolve");
    passed &= require(
        inspector_asset_state("", "") == InspectorAssetState::None,
        "Empty resource reference was incorrectly marked Missing");

    return passed ? 0 : 1;
}
