#include "AssetBounds.h"

#include <algorithm>
#include <array>
#include <limits>

Aabb::Aabb() {
    reset();
}

Aabb::Aabb(const glm::vec3& minimum, const glm::vec3& maximum)
    : min(minimum), max(maximum) {}

Aabb Aabb::invalid() {
    return Aabb{};
}

bool Aabb::valid() const {
    return min.x <= max.x && min.y <= max.y && min.z <= max.z;
}

glm::vec3 Aabb::center() const {
    return valid() ? (min + max) * 0.5f : glm::vec3(0.0f);
}

glm::vec3 Aabb::extent() const {
    return valid() ? (max - min) * 0.5f : glm::vec3(0.0f);
}

glm::vec3 Aabb::size() const {
    return valid() ? max - min : glm::vec3(0.0f);
}

void Aabb::reset() {
    const float infinity = std::numeric_limits<float>::infinity();
    min = glm::vec3(infinity);
    max = glm::vec3(-infinity);
}

void Aabb::expand(const glm::vec3& point) {
    min = glm::min(min, point);
    max = glm::max(max, point);
}

void Aabb::expand(const Aabb& bounds) {
    if (!bounds.valid()) {
        return;
    }

    if (!valid()) {
        min = bounds.min;
        max = bounds.max;
        return;
    }

    min = glm::min(min, bounds.min);
    max = glm::max(max, bounds.max);
}

Aabb Aabb::transformed(const glm::mat4& transform) const {
    if (!valid()) {
        return Aabb::invalid();
    }

    const std::array<glm::vec3, 8> corners{{
        {min.x, min.y, min.z},
        {max.x, min.y, min.z},
        {min.x, max.y, min.z},
        {max.x, max.y, min.z},
        {min.x, min.y, max.z},
        {max.x, min.y, max.z},
        {min.x, max.y, max.z},
        {max.x, max.y, max.z},
    }};

    Aabb result;
    for (const glm::vec3& corner : corners) {
        const glm::vec4 transformed_corner = transform * glm::vec4(corner, 1.0f);
        result.expand(glm::vec3(transformed_corner) / transformed_corner.w);
    }
    return result;
}
