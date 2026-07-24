#pragma once

#include "../assets/core/AssetBounds.h"

#include <array>
#include <glm/glm.hpp>

class Frustum {
public:
    static Frustum from_view_projection(const glm::mat4& view_projection);
    bool intersects(const Aabb& bounds) const;

private:
    std::array<glm::vec4, 6> planes_{};
};
