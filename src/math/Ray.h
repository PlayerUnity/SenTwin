#pragma once

#include <glm/vec3.hpp>

namespace sentwin::math {

// The existing ModelDropRay value, shared without a second ray representation.
// Query-produced rays are normalized. Consumers accepting caller-built rays
// must validate/normalize them (intersect_ray_plane does so).
struct Ray {
    glm::vec3 origin;
    glm::vec3 direction;
};

} // namespace sentwin::math
