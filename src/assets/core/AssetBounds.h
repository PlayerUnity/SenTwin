#pragma once

#include <glm/glm.hpp>

struct Aabb {
    glm::vec3 min;
    glm::vec3 max;

    Aabb();
    Aabb(const glm::vec3& minimum, const glm::vec3& maximum);

    static Aabb invalid();

    bool valid() const;
    glm::vec3 center() const;
    glm::vec3 extent() const;
    glm::vec3 size() const;

    void reset();
    void expand(const glm::vec3& point);
    void expand(const Aabb& bounds);

    Aabb transformed(const glm::mat4& transform) const;
};
