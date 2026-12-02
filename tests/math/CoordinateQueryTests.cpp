#include "math/CoordinateQuery.h" // Pure query target only links GLM and the core.
#include "QueryTestChecks.h"
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <iostream>
#include <limits>

void run_geometry_query_tests();
void run_screen_mapping_tests();

namespace {
using namespace sentwin::math;
using namespace sentwin::tests;

glm::mat4 flipped(glm::mat4 projection) { projection[1][1] *= -1; return projection; }
glm::mat4 reversed(glm::mat4 projection) {
    for (int c = 0; c < 4; ++c) projection[c][2] = projection[c][3] - projection[c][2];
    return projection;
}

void perspective_tests() {
    const glm::mat4 view(1);
    const auto projection = flipped(glm::perspectiveRH_ZO(glm::radians(90.0f), 2.0f, 1.0f, 11.0f));
    const CameraProjectionView camera{view, projection};
    const auto center = viewport_ray(camera, {{.5f, .5f}});
    check(center.success(), "center ray");
    close(center.value->origin, glm::vec3(0, 0, -1), "ray begins on near device plane");
    close(center.value->direction, glm::vec3(0, 0, -1), "center direction");
    for (const glm::vec2 uv : {glm::vec2(0, 0), {1, 0}, {0, 1}, {1, 1}, {.625f, .25f}}) {
        const glm::vec3 near((uv.x * 2 - 1) * 2, -(uv.y * 2 - 1), -1);
        const auto ray = viewport_ray(camera, {uv});
        check(ray.success(), "corner ray");
        close(ray.value->origin, near, "known corner near point");
        close(ray.value->direction, glm::normalize(near), "known corner direction");
        close(glm::length(ray.value->direction), 1, "normalized direction");
    }
    for (float aspect : {.5f, 1.0f, 2.0f, 3.0f}) {
        const auto p = flipped(glm::perspectiveRH_ZO(glm::radians(60.0f), aspect, .1f, 1000.0f));
        for (const glm::vec3 world : {glm::vec3(0, 0, -1), {.2f, .3f, -2}, {-3, 1, -10}, {0, 0, -900}}) {
            const auto vp = world_to_viewport({view, p}, world);
            check(vp.success() && vp.value->in_front, "project front point");
            const auto restored = viewport_to_world({view, p}, vp.value->point, {vp.value->device_depth});
            check(restored.success(), "unproject projected depth");
            close(*restored.value, world, "world viewport world", 8e-4f);
        }
    }
    const auto known = world_to_viewport(camera, {1, 1, -2});
    close(known.value->point.value, glm::vec2(.625f, .25f), "Vulkan Y-down convention");
    close(known.value->device_depth, .55f, "device depth not linear view distance");
    const ScreenViewportRect image{{100, 300}, {800, 400}};
    const auto screen = world_to_screen(camera, image, {1, 1, -2});
    check(screen.success() && screen.value->inside_frustum(), "screen projection classification");
    close(screen.value->point.pixels, glm::vec2(600, 400), "actual image rect mapping");
    const auto world = screen_to_world(camera, image, screen.value->point, {screen.value->device_depth});
    check(world.success(), "screen world inverse"); close(*world.value, glm::vec3(1, 1, -2), "screen world round trip");
    const auto screen_ray_value = screen_ray(camera, image, screen.value->point);
    close(screen_ray_value.value->direction, glm::normalize(glm::vec3(1, 1, -2)), "screen and viewport ray share image");
    const auto outside = world_to_viewport(camera, {100, 0, -2});
    check(outside.success() && outside.value->in_front && !outside.value->inside_image &&
        !outside.value->inside_frustum() && outside.value->point.value.x > 1, "offscreen is not mathematical failure or clamp");
    const auto outside_world = viewport_to_world(camera, outside.value->point, {outside.value->device_depth});
    close(*outside_world.value, glm::vec3(100, 0, -2), "outside math round trip");
    const auto behind = world_to_viewport(camera, {0, 0, 2});
    check(behind.success() && !behind.value->in_front && !behind.value->inside_frustum(),
        "behind-camera finite projection succeeds with separate front flag");
    check(!world_to_viewport(camera, {0, 0, 0}).value, "camera plane cannot fabricate a screen point");
    for (float depth : {0.0f, 1.0f}) {
        const auto endpoint = viewport_to_world(camera, {{.5f, .5f}}, {depth});
        check(endpoint.success(), "finite near/far point");
        close(endpoint.value->z, depth == 0 ? -1.0f : -11.0f, "near/far device convention");
    }
    check(!world_to_viewport(camera, {0, 0, -.5f}).value->inside_depth, "before near plane classified");
    check(!world_to_viewport(camera, {0, 0, -20}).value->inside_depth, "beyond far plane classified");
    auto moved_view = glm::lookAt(glm::vec3(7, 3, 9), glm::vec3(8, 3, 9), glm::vec3(0, 1, 0));
    const auto moved = viewport_ray({moved_view, projection}, {{.5f, .5f}});
    check(moved.success(), "translated rotated camera ray");
    close(moved.value->origin, glm::vec3(8, 3, 9), "translated near origin");
    close(moved.value->direction, glm::vec3(1, 0, 0), "rotated camera forward");
    const auto translated = world_to_viewport({moved_view, projection}, {12, 3, 9});
    close(translated.value->point.value, glm::vec2(.5f), "translated camera center");
}

void alternate_matrix_tests() {
    const glm::mat4 view(1);
    const auto legacy = flipped(glm::perspectiveRH_NO(glm::radians(90.0f), 2.0f, 1.0f, 11.0f));
    const auto point = world_to_viewport({view, legacy}, {1, 1, -2});
    close(point.value->device_depth, .1f, "legacy matrix is not silently remapped to ZO");
    const auto ray = viewport_ray({view, legacy}, {{.5f, .5f}});
    close(ray.value->origin.z, -22.0f / 12, "legacy effective device-zero plane");
    for (const auto type : {ProjectionType::Perspective, ProjectionType::Orthographic}) {
        const auto p = flipped(type == ProjectionType::Perspective
            ? glm::perspectiveRH_ZO(glm::radians(90.0f), 2.0f, 1.0f, 11.0f)
            : glm::orthoRH_ZO(-2.0f, 2.0f, -1.0f, 1.0f, 1.0f, 11.0f));
        const auto reverse_p = reversed(p);
        const CameraProjectionView reverse_camera{view, reverse_p, type, DeviceDepthConvention::ReversedZeroToOne};
        for (const glm::vec2 uv : {glm::vec2(.5f), {0, 0}, {1, 1}}) {
            const auto forward = viewport_ray({view, p, type}, {uv});
            const auto reverse = viewport_ray(reverse_camera, {uv});
            check(forward.success() && reverse.success(), "perspective/orthographic forward/reverse math");
            close(reverse.value->origin, forward.value->origin, "reverse depth near origin");
            close(reverse.value->direction, forward.value->direction, "reverse depth physical direction");
            if (type == ProjectionType::Orthographic)
                close(reverse.value->direction, glm::vec3(0, 0, -1), "orthographic rays parallel, origins differ");
        }
        const auto a = viewport_to_world(reverse_camera, {{.5f, .5f}}, {1});
        const auto b = viewport_to_world(reverse_camera, {{.5f, .5f}}, {0});
        close(a.value->z, -1, "reverse near=1"); close(b.value->z, -11, "reverse far=0");
        const auto projected = world_to_viewport(reverse_camera, {.2f, .3f, -3});
        const auto restored = viewport_to_world(reverse_camera, projected.value->point, {projected.value->device_depth});
        close(*restored.value, glm::vec3(.2f, .3f, -3), "reverse/orthographic round trip");
    }
    // Infinite RH ZO matrix fixture: far endpoint is at infinity, but a ray does
    // not need to manufacture a huge finite far point or use a fixed far plane.
    auto infinite = flipped(glm::perspectiveRH_ZO(glm::radians(90.0f), 2.0f, 1.0f, 11.0f));
    infinite[2][2] = -1; infinite[3][2] = -1;
    for (const bool reverse : {false, true}) {
        const auto p = reverse ? reversed(infinite) : infinite;
        const CameraProjectionView camera{view, p, ProjectionType::Perspective, reverse ?
            DeviceDepthConvention::ReversedZeroToOne : DeviceDepthConvention::ForwardZeroToOne};
        check(viewport_to_world(camera, {{.5f, .5f}}, {reverse ? 0.0f : 1.0f}).status == QueryStatus::PointAtInfinity,
            "infinite far unprojection is an explicit non-result");
        const auto infinite_ray = viewport_ray(camera, {{.5f, .5f}});
        check(infinite_ray.success(), "infinite projection ray uses interior depth");
        close(infinite_ray.value->origin, glm::vec3(0, 0, -1), "infinite near point");
        close(infinite_ray.value->direction, glm::vec3(0, 0, -1), "infinite physical ray direction");
    }
}

void prepared_batch_tests() {
    glm::mat4 view(1);
    const auto p=flipped(glm::perspectiveRH_ZO(glm::radians(60.f),2.f,.1f,10000.f));
    const auto batch=prepare_camera_projection({view,p});
    check(batch.success(),"prepare validated synchronous batch");
    const ScreenViewportRect image{{100,300},{800,400}};
    for (const auto point : {glm::vec3(1,1,-3),{-10,3,-4},{0,0,2}}) {
        const auto before=world_to_screen({view,p},image,point);
        const auto cached=world_to_screen(*batch.value,image,point);
        check(before.success() && cached.success(),"batch and one-shot project");
        close(cached.value->point.pixels,before.value->point.pixels,"batch projection equivalent");
        check(cached.value->inside_frustum()==before.value->inside_frustum(),"batch classification equivalent");
    }
    const auto ray=screen_ray(*batch.value,image,{{500,500}});
    check(ray.success(),"prepared ray");
    const auto projected=world_to_viewport(*batch.value,{1,1,-3});
    close(*viewport_to_world(*batch.value,projected.value->point,{projected.value->device_depth}).value,
        glm::vec3(1,1,-3),"batch unprojection");
    view=glm::translate(glm::mat4(1),glm::vec3(-4,0,0));
    close(viewport_ray(*batch.value,{{.5f,.5f}}).value->origin.x,0,"captured pure math has no live camera authority");
    close(viewport_ray({view,p},{{.5f,.5f}}).value->origin.x,4,"fresh borrowed call sees changed matrix");
    check(!prepare_camera_projection({view,glm::mat4(0)}),"invalid batch not created");
}

void invalid_tests() {
    const glm::mat4 view(1);
    auto p = flipped(glm::perspectiveRH_ZO(glm::radians(60.0f), 1.0f, .1f, 100000.0f));
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const auto singular = glm::mat4(0);
    check(!world_to_viewport({singular, p}, {0, 0, -1}).value, "singular View cannot project successfully");
    check(viewport_ray({view, singular}, {{.5f, .5f}}).status == QueryStatus::SingularMatrix, "singular projection");
    auto invalid = p; invalid[0][0] = nan;
    check(viewport_ray({view, invalid}, {{.5f, .5f}}).status == QueryStatus::InvalidMatrix, "NaN matrix");
    check(!world_to_viewport({view, p}, {0, inf, -1}).value, "nonfinite world");
    check(!viewport_ray({view, p}, {{nan, .5f}}).value, "nonfinite viewport");
    for (const float depth : {-1.0f, 1.01f, nan, inf})
        check(viewport_to_world({view, p}, {{.5f, .5f}}, {depth}).status == QueryStatus::InvalidDepth, "invalid device depth");
    check(!screen_ray({view, p}, {{0, 0}, {0, 600}}, {{0, 0}}).value, "zero image extent");
    check(viewport_ray({view, p, static_cast<ProjectionType>(99)}, {{.5f, .5f}}).status == QueryStatus::UnsupportedProjection,
        "bad projection metadata");
    check(viewport_ray({view, p, ProjectionType::Perspective, static_cast<DeviceDepthConvention>(99)}, {{.5f, .5f}}).status ==
        QueryStatus::UnsupportedDepthConvention, "bad depth metadata");
    check(viewport_ray({view, p, ProjectionType::Orthographic}, {{.5f, .5f}}).status == QueryStatus::UnsupportedProjection,
        "mismatched projection type rejected");
    check(viewport_ray({view, p, ProjectionType::Perspective, DeviceDepthConvention::ReversedZeroToOne}, {{.5f, .5f}}).status ==
        QueryStatus::UnsupportedDepthConvention, "mislabeled depth direction cannot produce a backward ray");
    const auto small_p = p * 1e-9f;
    const auto normal = viewport_ray({view, p}, {{.25f, .75f}});
    const auto scaled = viewport_ray({view, small_p}, {{.25f, .75f}});
    check(normal.success() && scaled.success(), "small determinant does not imply singular");
    close(normal.value->direction, scaled.value->direction, "homogeneous projection scale invariance");
    const auto far = viewport_to_world({view, p}, {{.5f, .5f}}, {1});
    check(far.success() && std::isfinite(far.value->z), "real long far plane does not trip an absolute w threshold");
    const auto large_view = glm::lookAt(glm::vec3(1000000, 2000000, 3000000),
        glm::vec3(1000000, 2000000, 2999999), glm::vec3(0, 1, 0));
    const glm::vec3 large_point(1000001, 2000001, 2999990);
    const auto large = world_to_viewport({large_view, p}, large_point);
    check(large.success() && large.value->in_front, "large-coordinate projection");
    const auto large_restored = viewport_to_world({large_view, p}, large.value->point, {large.value->device_depth});
    check(large_restored.success(), "large-coordinate inverse");
    close(glm::length(*large_restored.value - large_point), 0, "large-coordinate absolute world error", .5f);
}
}

int main() {
    try {
        perspective_tests(); alternate_matrix_tests(); invalid_tests(); prepared_batch_tests();
        run_geometry_query_tests(); run_screen_mapping_tests();
        std::cout << "Coordinate, screen mapping, ray and plane queries passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
