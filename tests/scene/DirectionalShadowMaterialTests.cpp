#include "scene/DirectionalShadowMaterial.h"

#include <iostream>

namespace {
bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}
}

int main() {
    using namespace sentwin::scene;
    bool passed = true;
    SceneDirectionalLightRenderData light;
    light.game_object_id = GameObjectId::from_string("light");
    light.active = true;
    light.cast_shadows = true;
    light.shadow_strength = 0.75f;
    light.shadow_bias = 0.002f;
    light.shadow_normal_bias = 0.03f;
    light.shadow_distance = 80.0f;
    light.shadow_resolution = 2048;
    DirectionalShadowView view;
    view.valid = true;
    view.world_to_shadow = glm::mat4(1.0f);

    const auto enabled = build_directional_shadow_uniform(
        view, light, {0.0f, -1.0f, 0.0f}, true, true);
    passed &= require(enabled.enabled() &&
        enabled.parameters.x == 0.75f &&
        enabled.parameters.w == 1.0f / 2048.0f,
        "enabled shadow settings were not packed correctly");
    const auto enabled_statistics =
        directional_shadow_main_pass_statistics(enabled);
    passed &= require(enabled_statistics.shadow_enabled &&
        enabled_statistics.pcf_samples_per_receiver == 9,
        "fixed PCF kernel statistics are not 3x3");
    glm::vec3 coordinate;
    passed &= require(project_directional_shadow_coordinate(
        enabled, {0.5f, 0.5f, 0.5f}, coordinate),
        "in-range shadow coordinate was rejected");
    passed &= require(!project_directional_shadow_coordinate(
        enabled, {1.1f, 0.5f, 0.5f}, coordinate),
        "out-of-range receiver was not treated as fully lit");

    const auto missing = build_directional_shadow_uniform(
        view, light, {0.0f, -1.0f, 0.0f}, false, false);
    passed &= require(!missing.enabled() &&
        !project_directional_shadow_coordinate(
            missing, {0.5f, 0.5f, 0.5f}, coordinate),
        "missing shadow descriptor did not select fully-lit fallback");
    passed &= require(
        directional_shadow_main_pass_statistics(missing)
            .pcf_samples_per_receiver == 0,
        "disabled main pass reported PCF samples");
    light.cast_shadows = false;
    passed &= require(!build_directional_shadow_uniform(
        view, light, {0.0f, -1.0f, 0.0f}, true, true).enabled(),
        "CastShadows=false did not disable sampling");
    light.cast_shadows = true;
    light.game_object_id = {};
    passed &= require(!build_directional_shadow_uniform(
        view, light, {0.0f, -1.0f, 0.0f}, true, true).enabled(),
        "missing directional light did not select fully-lit fallback");
    light.game_object_id = GameObjectId::from_string("light");
    const auto manual = build_directional_shadow_uniform(
        view, light, {0.0f, -1.0f, 0.0f}, true, false);
    passed &= require(manual.enabled() && manual.state.z < 0.5f,
        "shader depth-compare fallback was not kept enabled");
    return passed ? 0 : 1;
}
