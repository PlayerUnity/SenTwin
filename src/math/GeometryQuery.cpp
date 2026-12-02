#include "GeometryQuery.h"
#include "QueryNumeric.h"

namespace sentwin::math {

QueryResult<Ray> normalized_ray(const Ray& ray) {
    if (!detail::finite(ray.origin) || !detail::finite(ray.direction))
        return QueryResult<Ray>::failed(QueryStatus::InvalidArgument);
    const auto direction = glm::dvec3(ray.direction);
    const auto magnitude = detail::length(direction);
    if (!(magnitude > 0)) return QueryResult<Ray>::failed(QueryStatus::DegenerateRay);
    return QueryResult<Ray>::ok({ray.origin, glm::vec3(direction / magnitude)});
}

QueryResult<Plane> plane_from_point_normal(glm::vec3 point, glm::vec3 normal) {
    if (!detail::finite(point) || !detail::finite(normal))
        return QueryResult<Plane>::failed(QueryStatus::InvalidPlane);
    const auto magnitude = detail::length(glm::dvec3(normal));
    if (!(magnitude > 0)) return QueryResult<Plane>::failed(QueryStatus::InvalidPlane);
    const auto unit = glm::dvec3(normal) / magnitude;
    const auto coefficients = detail::float_vector(glm::dvec4(unit, -glm::dot(unit, glm::dvec3(point))));
    if (!coefficients) return QueryResult<Plane>::failed(QueryStatus::UnrepresentableResult);
    return QueryResult<Plane>::ok({glm::vec3(*coefficients), coefficients->w});
}

QueryResult<RayPlaneHit> intersect_ray_plane(const Ray& ray, const Plane& plane,
    float angular_tolerance, float distance_tolerance) {
    if (!std::isfinite(angular_tolerance) || angular_tolerance < 0 || angular_tolerance >= 1 ||
        !std::isfinite(distance_tolerance) || distance_tolerance < 0)
        return QueryResult<RayPlaneHit>::failed(QueryStatus::InvalidArgument);
    const auto normalized = normalized_ray(ray);
    if (!normalized) return QueryResult<RayPlaneHit>::failed(normalized.status);
    if (!detail::finite(plane.normal) || !std::isfinite(plane.offset))
        return QueryResult<RayPlaneHit>::failed(QueryStatus::InvalidPlane);
    const auto magnitude = detail::length(glm::dvec3(plane.normal));
    if (!(magnitude > 0)) return QueryResult<RayPlaneHit>::failed(QueryStatus::InvalidPlane);
    const auto normal = glm::dvec3(plane.normal) / magnitude;
    const auto direction = glm::dvec3(ray.direction) / detail::length(glm::dvec3(ray.direction));
    const auto origin = glm::dvec3(ray.origin);
    const double denominator = glm::dot(normal, direction);
    const double signed_distance = glm::dot(normal, origin) + double(plane.offset) / magnitude;
    if (std::abs(denominator) <= angular_tolerance)
        return QueryResult<RayPlaneHit>::failed(std::abs(signed_distance) <= distance_tolerance
            ? QueryStatus::Coplanar : QueryStatus::Parallel);
    const double distance = -signed_distance / denominator;
    if (distance < 0) return QueryResult<RayPlaneHit>::failed(QueryStatus::BehindRay);
    const auto point = detail::float_vector(origin + direction * distance);
    if (!point || !std::isfinite(distance) || distance > std::numeric_limits<float>::max())
        return QueryResult<RayPlaneHit>::failed(QueryStatus::UnrepresentableResult);
    return QueryResult<RayPlaneHit>::ok({*point, static_cast<float>(distance)});
}

} // namespace sentwin::math
