#pragma once

#include "QueryResult.h"
#include "Ray.h"

namespace sentwin::math {

// dot(normal, world) + offset = 0. Non-unit normals are supported.
struct Plane {
    glm::vec3 normal;
    float offset = 0;
};

struct RayPlaneHit {
    glm::vec3 point;
    float distance = 0; // World distance, even for a caller-built non-unit ray.
};

QueryResult<Ray> normalized_ray(const Ray& ray);
QueryResult<Plane> plane_from_point_normal(glm::vec3 point, glm::vec3 normal);

// angular_tolerance is |cos(angle)| after normalization; distance_tolerance is
// in world units, used only to distinguish parallel from coplanar rays.
QueryResult<RayPlaneHit> intersect_ray_plane(const Ray& ray, const Plane& plane,
    float angular_tolerance = 1e-6f, float distance_tolerance = 1e-5f);

} // namespace sentwin::math
