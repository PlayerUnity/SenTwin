#include "scene/DirectionalShadowViewBuilder.h"

#include <cmath>
#include <iostream>

namespace {
bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

bool finite(const glm::mat4& value) {
    for (glm::length_t column = 0; column < 4; ++column)
        for (glm::length_t row = 0; row < 4; ++row)
            if (!std::isfinite(value[column][row])) return false;
    return true;
}

float matrix_difference(const glm::mat4& left, const glm::mat4& right) {
    float result = 0.0f;
    for (glm::length_t column = 0; column < 4; ++column)
        for (glm::length_t row = 0; row < 4; ++row)
            result = std::max(result,
                std::abs(left[column][row] - right[column][row]));
    return result;
}
}

int main() {
    using namespace sentwin::scene;
    bool passed = true;
    DirectionalShadowViewBuildInput input;
    input.light.game_object_id = GameObjectId::from_string("light");
    input.camera.game_object_id = GameObjectId::from_string("camera");
    input.camera.transform.position = {0.0f, 2.0f, 5.0f};
    input.camera.field_of_view_degrees = 60.0f;
    input.camera.near_plane = 0.1f;
    input.camera.far_plane = 1000.0f;
    input.viewport_width = 1920;
    input.viewport_height = 1080;
    input.shadow_distance = 100.0f;
    input.shadow_map_resolution = 2048;
    input.caster_bounds = Aabb({-25.0f, -5.0f, -100.0f},
                               {25.0f, 25.0f, 10.0f});

    const auto base = DirectionalShadowViewBuilder::build(input);
    passed &= require(base.valid && finite(base.light_view) &&
        finite(base.light_projection) && finite(base.light_view_projection) &&
        finite(base.world_to_shadow) && base.coverage_bounds.valid() &&
        base.texel_world_size.x > 0.0f && base.texel_world_size.y > 0.0f,
        "Default directional shadow view is invalid or non-finite");
    passed &= require(base.light_frustum.intersects(base.coverage_bounds),
        "Directional light frustum does not contain its coverage bounds");

    auto near_up = input;
    near_up.light.transform.set_euler_degrees({90.0f, 0.0f, 0.0f});
    const auto up_result = DirectionalShadowViewBuilder::build(near_up);
    passed &= require(up_result.valid && finite(up_result.light_view_projection),
        "Light direction near world Up caused lookAt degeneration");

    auto moved = input;
    moved.camera.transform.position.x += base.texel_world_size.x * 0.2f;
    const auto moved_result = DirectionalShadowViewBuilder::build(moved);
    passed &= require(moved_result.valid &&
        matrix_difference(base.world_to_shadow, moved_result.world_to_shadow) < 1.0e-4f,
        "Sub-texel camera movement was not stabilized by texel snapping");

    auto shared = input;
    SceneCameraRenderData second_camera = input.camera;
    second_camera.game_object_id = GameObjectId::from_string("game-camera");
    second_camera.transform.position.x += 40.0f;
    shared.additional_camera = second_camera;
    shared.caster_bounds = Aabb::invalid();
    const auto shared_result = DirectionalShadowViewBuilder::build(shared);
    passed &= require(shared_result.valid &&
        shared_result.coverage_bounds.max.x > base.coverage_bounds.max.x,
        "Shared shadow view does not cover the second camera");

    auto wide_game = shared;
    wide_game.additional_camera_aspect = 3.0f;
    wide_game.light.transform.set_euler_degrees({-50.0f, 30.0f, 0.0f});
    const auto wide_view = DirectionalShadowViewBuilder::build(wide_game);
    const float half_height = std::tan(glm::radians(30.0f)) * wide_game.shadow_distance;
    const glm::vec3 far_center = second_camera.transform.position -
        glm::vec3(0, 0, wide_game.shadow_distance);
    for (float side : {-1.0f, 1.0f}) {
        const auto wide_corner = far_center + glm::vec3(3.0f * half_height, side * half_height, 0.0f);
        const auto shadow = wide_view.world_to_shadow * glm::vec4(wide_corner, 1.0f);
        passed &= require(wide_view.valid && shadow.x >= 0.0f && shadow.x <= 1.0f &&
            shadow.y >= 0.0f && shadow.y <= 1.0f,
            "Wide Game view is clipped in the shared directional map");
    }
    wide_game.additional_camera->active = false;
    const auto scene_only = DirectionalShadowViewBuilder::build(wide_game);
    passed &= require(scene_only.valid && scene_only.texel_world_size.x < wide_view.texel_world_size.x &&
        scene_only.coverage_bounds.max.x < wide_view.coverage_bounds.max.x,
        "Inactive Game camera consumes directional map coverage from Scene");

    auto extreme = input;
    extreme.shadow_distance = 100000.0f;
    const auto extreme_result = DirectionalShadowViewBuilder::build(extreme);
    passed &= require(extreme_result.valid &&
        finite(extreme_result.light_view_projection),
        "Large finite ShadowDistance produced an invalid matrix");

    auto invalid_bounds = input;
    invalid_bounds.caster_bounds = Aabb::invalid();
    passed &= require(DirectionalShadowViewBuilder::build(invalid_bounds).valid,
        "Invalid optional caster bounds incorrectly disabled camera coverage");
    auto no_camera = input;
    no_camera.camera.game_object_id = {};
    auto zero_viewport = input;
    zero_viewport.viewport_width = 0;
    auto invalid_resolution = input;
    invalid_resolution.shadow_map_resolution = 1536;
    passed &= require(!DirectionalShadowViewBuilder::build(no_camera).valid &&
        !DirectionalShadowViewBuilder::build(zero_viewport).valid &&
        !DirectionalShadowViewBuilder::build(invalid_resolution).valid,
        "Invalid shadow input did not safely disable the frame shadow view");

    return passed ? 0 : 1;
}
