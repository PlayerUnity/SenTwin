#include "math/CoordinateQuery.h"
#include "QueryTestChecks.h"
#include "Camera.h"
#include "editor/EditorCamera.h"
#include "editor/ModelAssetDrop.h"
#include "input/GLFWPlatformInputBackend.h"
#include "scene/SceneRenderData.h"
#include <iostream>
#include <memory>
#include <type_traits>

namespace {
void check_scene_camera_framing(GLFWwindow* window) {
    using namespace sentwin::tests;
    using sentwin::editor::scene_view::FocusDistance;
    using sentwin::editor::scene_view::FocusTarget;
    EditorCamera camera;
    constexpr float narrow_view = 0.45f;
    const auto frame = [&](const FocusTarget& target, float aspect) {
        const float yaw = camera.yaw_radians();
        const float pitch = camera.pitch_radians();
        camera.update(window, false, 0.1f, 0.0f, false, aspect, &target, 7);
        for (int i = 0; i < 6; ++i) {
            check(camera.yaw_radians() == yaw && camera.pitch_radians() == pitch,
                "framing is translation only throughout the transition");
            camera.update(window, false, 0.1f, 0.0f, false, aspect, nullptr, 7);
        }
    };
    const auto check_fit = [&](const Aabb& bounds, float aspect, bool depth_only = false) {
        const auto matrix = camera.projection_matrix(aspect) * camera.view_matrix();
        const auto projected_center = matrix * glm::vec4(bounds.center(), 1);
        close(projected_center.x / projected_center.w, 0.0f, "framed center x");
        close(projected_center.y / projected_center.w, 0.0f, "framed center y");
        for (int corner = 0; corner < 8; ++corner) {
            const glm::vec3 point(corner & 1 ? bounds.max.x : bounds.min.x,
                corner & 2 ? bounds.max.y : bounds.min.y, corner & 4 ? bounds.max.z : bounds.min.z);
            const auto clip = matrix * glm::vec4(point, 1);
            check(clip.w > 0.0f && clip.z >= 0.0f && clip.z <= clip.w,
                "framed corners stay inside Vulkan's actual near and far clip planes");
            if (!depth_only)
                check(std::abs(clip.x) <= clip.w && std::abs(clip.y) <= clip.w,
                    "framing fits every corner in both viewport dimensions");
        }
    };

    const FocusTarget child{Aabb({5.2f, 2.5f, -4.5f}, {6.8f, 3.5f, -3.5f})};
    const glm::vec3 original_position(-22, 16, 26);
    camera.set_pose(original_position, 0.35f, -0.18f);
    frame(child, narrow_view);
    check_fit(child.bounds, narrow_view);
    const auto first_position = camera.position();
    const float close_distance = glm::distance(first_position, child.bounds.center());
    check(close_distance < glm::distance(original_position, child.bounds.center()),
        "first framing moves an initially distant camera closer");
    frame({child.bounds, FocusDistance::Wide}, narrow_view);
    check_fit(child.bounds, narrow_view);
    check(glm::distance(camera.position(), child.bounds.center()) > close_distance * 1.4f,
        "wide framing leaves visibly more space around the same child");
    frame(child, narrow_view);
    close(camera.position(), first_position, "returning to close framing restores the original composition");

    const FocusTarget panel{Aabb({-0.01f, -1.0f, -1.5f}, {0.01f, 1.0f, 1.5f})};
    camera.set_pose({1.0f, 0.0f, 8.0f}, 0, 0);
    frame(panel, 1.8f);
    close(camera.position().x, 0.0f, "a thin child is centered without changing heading");
    check_fit(panel.bounds, 1.8f);

    const FocusTarget small{Aabb({-0.006f, -0.003f, -0.004f}, {0.006f, 0.003f, 0.004f})};
    camera.set_pose({0, 0, 3}, 0, 0);
    frame(small, 1.0f);
    check(camera.position().z < 0.03f && camera.near_plane() < 0.01f,
        "small child sets a proportional camera distance and a smaller near plane");
    check_fit(small.bounds, 1.0f);
    const float detail_near_plane = camera.near_plane();
    for (int i = 0; i < 3; ++i) camera.update(window, true, 0.1f, 120.0f, false, 1.0f, nullptr, 7);
    check(camera.position().z > small.bounds.max.z, "wheel zoom cannot pass through the framed surface");
    check_fit(small.bounds, 1.0f, true);

    // Leave the selected part without making another framing request. Check
    // a different surface at 15 mm, first with A offscreen and then behind us.
    camera.apply_pointer_motion({.captured_delta = glm::vec2(-800.0f, 0.0f), .middle_down = true});
    camera.update(window, true, 0.1f, -2.0f, false, 1.0f, nullptr, 7);
    check(camera.position().x > 1.0f && camera.position().z > 0.5f,
        "navigation leaves the framed part");
    check(camera.near_plane() <= detail_near_plane + 1.0e-6f,
        "leaving part A keeps the small-part near plane when viewing other geometry");
    const auto neighbor_position = camera.position();
    check_fit(Aabb(neighbor_position + glm::vec3(-0.002f, -0.002f, -0.025f),
        neighbor_position + glm::vec3(0.002f, 0.002f, -0.015f)), 1.0f);

    camera.apply_pointer_motion({.captured_delta = glm::vec2(glm::radians(180.0f) / 0.006f, 0.0f),
        .right_down = true});
    camera.update(window, true, 0.1f, 0.0f, false, 1.0f, nullptr, 7);
    check(camera.near_plane() <= detail_near_plane + 1.0e-6f,
        "turning away from part A keeps the detail near plane");
    check_fit(Aabb(neighbor_position + glm::vec3(-0.002f, -0.002f, 0.015f),
        neighbor_position + glm::vec3(0.002f, 0.002f, 0.025f)), 1.0f);

    frame({small.bounds, FocusDistance::Wide}, 1.0f);
    check(camera.near_plane() <= detail_near_plane + 1.0e-6f,
        "wider framing of the same small part keeps its clip scale");
    frame(panel, 1.0f);
    check(camera.near_plane() > detail_near_plane * 2.0f,
        "framing a larger object adopts that object's clip scale");
    frame(small, 1.0f);
    camera.update(window, false, 0.1f, 0.0f, false, 1.0f, nullptr, 8);
    close(camera.near_plane(), 0.1f, "changing Scenes clears the previous target's clip range");

    const FocusTarget all{Aabb({-150000.f, -500.f, -20000.f}, {150000.f, 500.f, 20000.f})};
    camera.set_pose({0, 0, 3}, 0, 0);
    frame(all, 1.0f);
    close(camera.yaw_radians(), 0.0f, "Frame All preserves the camera heading");
    check(camera.far_plane() > 100000.f, "large bounds extend the Scene camera far plane");
    check_fit(all.bounds, 1.0f);
}

void check_scene_camera_drag() {
    using namespace sentwin::tests;

    glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_NULL);
    check(glfwInit() == GLFW_TRUE, "initialize GLFW without a desktop window");
    struct TerminateGlfw { ~TerminateGlfw() { glfwTerminate(); } } terminate_glfw;
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window(
        glfwCreateWindow(64, 64, "Scene camera test", nullptr, nullptr), glfwDestroyWindow);
    check(window != nullptr, "create null-platform GLFW window");

    sentwin::input::GLFWPlatformInputBackend backend(window.get());
    check_scene_camera_framing(window.get());
    EditorCamera scene;
    scene.set_pose({0, 0, 0}, 0, 0);
    const auto apply_drag = [&](bool middle_down = false) {
        EditorCamera::PointerInput pointer{.right_down = !middle_down, .middle_down = middle_down};
        if (const auto delta = backend.editor_captured_mouse_delta())
            pointer.captured_delta = glm::vec2(delta->x, delta->y);
        scene.apply_pointer_motion(pointer);
    };
    const auto next_frame = [&] {
        backend.end_frame();
        backend.begin_frame();
    };

    backend.begin_frame();
    backend.handle_cursor_position(920, 520);
    apply_drag();
    check(backend.set_editor_mouse_capture(true), "start Scene capture");
    check(backend.editor_captured_mouse_delta().has_value(), "Scene capture active");
    for (int i = 0; i < 3; ++i) {
        next_frame();
        apply_drag();
        backend.set_editor_mouse_capture(true); // Scene refreshes the request each frame.
    }

    next_frame();
    backend.handle_cursor_position(480, 270);
    apply_drag();
    close(scene.yaw_radians(), 0.0f, "delayed first cursor event does not rotate");
    close(scene.pitch_radians(), 0.0f, "delayed first event does not change pitch");
    backend.set_editor_mouse_capture(true);
    next_frame();
    backend.handle_cursor_position(484, 268);
    backend.handle_cursor_position(490, 265);
    apply_drag();
    close(scene.yaw_radians(), .06f, "right drag applies all subsequent events");
    close(scene.pitch_radians(), .03f, "right drag applies vertical motion");
    next_frame();
    apply_drag();
    close(scene.yaw_radians(), .06f, "an empty frame does not replay motion");

    next_frame();
    backend.handle_cursor_position(500, 265);
    apply_drag(true);
    close(scene.position(), glm::vec3(0), "switching to middle drag drops motion from rotation");
    next_frame();
    backend.handle_cursor_position(520, 265);
    apply_drag(true);
    check(glm::length(scene.position()) > .05f, "middle drag pans");
    close(scene.yaw_radians(), .06f, "middle drag keeps orientation");

    const auto panned = scene.position();
    backend.set_editor_mouse_capture(false);
    check(!backend.editor_captured_mouse_delta(), "release clears captured motion");
    scene.apply_pointer_motion({.position = {930, 530}, .hand_down = true});
    close(scene.position(), panned, "hand tool ignores the restored cursor position");
    scene.apply_pointer_motion({.position = {950, 530}, .hand_down = true});
    check(glm::length(scene.position() - panned) > .05f, "uncaptured hand drag pans");
    scene.apply_pointer_motion({});

    backend.set_editor_mouse_capture(true);
    next_frame();
    backend.handle_cursor_position(400, 300);
    backend.handle_cursor_position(405, 298);
    apply_drag();
    close(scene.yaw_radians(), .09f, "new capture rebases, then applies real movement in the same frame");
    close(scene.pitch_radians(), .042f, "new capture applies same-frame vertical motion");
    glfwHideWindow(window.get());
    check(!backend.editor_captured_mouse_delta(), "focus loss clears pending motion");
    glfwShowWindow(window.get());
    glfwFocusWindow(window.get());
    backend.set_editor_mouse_capture(true);
    next_frame();
    backend.handle_cursor_position(710, 550);
    apply_drag();
    close(scene.yaw_radians(), .09f, "capture after focus loss establishes a fresh baseline");
    backend.set_cursor_locked(true);
    check(!backend.editor_captured_mouse_delta(), "runtime cursor lock does not feed Scene drag");
}
}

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

        check_scene_camera_drag();
        std::cout << "Actual Scene/Game camera compatibility passed without EditorLayer/Scene host\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
