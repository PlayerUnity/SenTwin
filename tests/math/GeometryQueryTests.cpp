#include "math/GeometryQuery.h" // Public header is independently includable.
#include "QueryTestChecks.h"
#include <limits>

void run_geometry_query_tests() {
    using namespace sentwin::math;
    using namespace sentwin::tests;
    for (float scale : {1e-30f, 1.0f, 8.0f, 1e30f}) {
        const Ray ray{{2, 5, 7}, {0, -scale, 0}};
        const Plane plane{{0, scale, 0}, -scale}; // y=1, deliberately non-unit.
        const auto hit = intersect_ray_plane(ray, plane);
        check(hit.success(), "non-unit ray/plane intersection");
        close(hit.value->point, glm::vec3(2, 1, 7), "scaled normal hit");
        close(hit.value->distance, 4, "world distance independent of direction/normal magnitude");
        const auto unit = normalized_ray(ray);
        check(unit.success(), "normalizing finite nonzero direction");
        close(glm::length(unit.value->direction), 1, "unit ray");
    }
    const auto made = plane_from_point_normal({0, 3, 0}, {0, 4, 0});
    check(made.success(), "point-normal plane creation");
    close(made.value->offset, -3, "normalized plane offset");
    const auto hit = intersect_ray_plane({{0, 5, 0}, {0, -2, 0}}, *made.value);
    check(hit.success(), "point-normal plane hit");
    close(hit.value->point, glm::vec3(0, 3, 0), "created plane point");
    check(intersect_ray_plane({{0, 5, 0}, {1, 0, 0}}, {{0, 2, 0}, 0}).status == QueryStatus::Parallel,
        "parallel ray is not a hit");
    check(intersect_ray_plane({{0, 5, 0}, {1, -1e-8f, 0}}, {{0, 2, 0}, 0}).status == QueryStatus::Parallel,
        "approximately parallel is angle-based");
    check(intersect_ray_plane({{0, 0, 0}, {1, 0, 0}}, {{0, 3, 0}, 0}).status == QueryStatus::Coplanar,
        "coplanar is distinct, not an arbitrary hit");
    check(intersect_ray_plane({{0, 5, 0}, {0, 1, 0}}, {{0, 2, 0}, 0}).status == QueryStatus::BehindRay,
        "backward intersection rejected");
    const auto at_origin = intersect_ray_plane({{0, 0, 0}, {0, 1, 0}}, {{0, 2, 0}, 0});
    check(at_origin.success(), "t=0 is a hit for a nonparallel ray");
    close(at_origin.value->distance, 0, "zero hit distance");
    check(intersect_ray_plane({{0, 0, 0}, {0, 0, 0}}, {{0, 1, 0}, 0}).status == QueryStatus::DegenerateRay,
        "zero direction rejected");
    check(intersect_ray_plane({{0, 1, 0}, {0, -1, 0}}, {{0, 0, 0}, 0}).status == QueryStatus::InvalidPlane,
        "zero normal rejected");
    const auto nan = std::numeric_limits<float>::quiet_NaN();
    check(!normalized_ray({{nan, 0, 0}, {0, 1, 0}}).value, "NaN origin has no fabricated result");
    check(!plane_from_point_normal({0, 0, 0}, {0, nan, 0}).value, "NaN normal rejected");
    check(!intersect_ray_plane({{0, 1, 0}, {0, -1, 0}}, {{0, 1, 0}, nan}).value, "NaN plane offset rejected");
    check(!intersect_ray_plane({{0, 1, 0}, {0, -1, 0}}, {{0, 1, 0}, 0}, -1).value,
        "invalid tolerance rejected");
    const auto oblique = intersect_ray_plane({{0, 2, 0}, {1, -1, 0}}, {{0, -4, 0}, 0});
    check(oblique.success(), "negative normal and oblique ray supported");
    close(oblique.value->point, glm::vec3(2, 0, 0), "oblique hit");
    close(oblique.value->distance, std::sqrt(8.0f), "oblique world distance");
}
