#include "math/CoordinateQuery.h"
#include "QueryTestChecks.h"
#include "Camera.h"
#include "editor/EditorCamera.h"
#include "editor/ModelAssetDrop.h"
#include "scene/SceneRenderData.h"
#include <iostream>
#include <type_traits>

int main() {
    using namespace sentwin::math;
    using namespace sentwin::tests;
    static_assert(std::is_same_v<Ray, sentwin::editor::ModelDropRay>);
    try {
        // This is the actual Game renderer value, not the compatibility
        // CameraObject quaternion convention or a newly invented Camera model.
        SceneCameraRenderData game;
        game.transform.position = {7, 3, 9}; game.transform.set_euler_degrees({10, 35, 0});
        game.transform.scale = {2, 1, 1};
        const auto view = game.view_matrix(), projection = game.projection_matrix(1.5f);
        const CameraProjectionView borrowed{view, projection};
        const auto world = viewport_to_world(borrowed, {{.25f, .75f}}, {.5f});
        check(world.success(), "real Game Camera inverse");
        const auto round_trip = world_to_viewport(borrowed, *world.value);
        check(round_trip.success() && round_trip.value->in_front, "real Game Camera project");
        close(round_trip.value->point.value, glm::vec2(.25f, .75f), "real Camera with rotation and scale", 1e-4f);
        const auto ray = viewport_ray(borrowed, {{.5f, .5f}});
        const auto expected_forward = glm::normalize(glm::vec3(glm::inverse(view) * glm::vec4(0, 0, -1, 0)));
        close(ray.value->direction, expected_forward, "use actual inverse View, not Vector3 Forward or conjugate");
        const auto old_ray = sentwin::editor::model_drop_ray(projection * view, {.5f, .5f});
        check(old_ray.has_value(), "unchanged old drop ray");
        close(ray.value->origin, old_ray->origin, "effective near origin compatible with old drop ray", 1e-4f);
        close(ray.value->direction, old_ray->direction, "existing finite-camera ray direction", 2e-4f);

        EditorCamera scene;
        scene.set_pose({0, 0, 0}, 0, 0);
        auto scene_view = scene.view_matrix(); auto scene_projection = scene.projection_matrix(2);
        const CameraProjectionView scene_borrow{scene_view, scene_projection};
        const auto near = viewport_ray(scene_borrow, {{.5f, .5f}});
        check(near.success(), "actual Scene camera far=100000");
        close(near.value->origin.z, -2 * scene.near_plane() * scene.far_plane() /
            (scene.near_plane() + scene.far_plane()), "actual default GLM effective near plane");
        close(near.value->direction, glm::vec3(0, 0, -1), "actual Scene camera center direction");
        // Borrowing is call-scoped, with no stale internal matrix authority.
        scene.set_pose({4, 5, 6}, 1.0f, .2f); scene_view = scene.view_matrix();
        const auto changed = viewport_ray(scene_borrow, {{.5f, .5f}});
        check(changed.success() && glm::length(changed.value->origin - near.value->origin) > 1,
            "borrowed matrix changes seen on next call");
        Camera prototype;
        const auto prototype_view = prototype.view_matrix(), prototype_p = prototype.projection_matrix(1);
        check(viewport_ray({prototype_view, prototype_p}, {{.5f, .5f}}).success(), "existing prototype also supported");
        std::cout << "Actual Scene/Game camera compatibility passed without EditorLayer/Scene host\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
