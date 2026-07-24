#include "Frustum.h"

#include <cmath>

Frustum Frustum::from_view_projection(const glm::mat4& matrix) {
    const glm::vec4 row0{
        matrix[0][0], matrix[1][0], matrix[2][0], matrix[3][0]};
    const glm::vec4 row1{
        matrix[0][1], matrix[1][1], matrix[2][1], matrix[3][1]};
    const glm::vec4 row2{
        matrix[0][2], matrix[1][2], matrix[2][2], matrix[3][2]};
    const glm::vec4 row3{
        matrix[0][3], matrix[1][3], matrix[2][3], matrix[3][3]};
    Frustum result;
    result.planes_ = {
        row3 + row0,
        row3 - row0,
        row3 + row1,
        row3 - row1,
        row2,
        row3 - row2,
    };
    for (glm::vec4& plane : result.planes_) {
        const float length = glm::length(glm::vec3(plane));
        if (length > 1.0e-6f) plane /= length;
    }
    return result;
}

bool Frustum::intersects(const Aabb& bounds) const {
    if (!bounds.valid()) return false;
    for (const glm::vec4& plane : planes_) {
        const glm::vec3 normal{plane};
        const glm::vec3 positive{
            normal.x >= 0.0f ? bounds.max.x : bounds.min.x,
            normal.y >= 0.0f ? bounds.max.y : bounds.min.y,
            normal.z >= 0.0f ? bounds.max.z : bounds.min.z,
        };
        if (glm::dot(normal, positive) + plane.w < 0.0f) return false;
    }
    return true;
}
