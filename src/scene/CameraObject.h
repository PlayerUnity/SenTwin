#pragma once

#include "Transform.h"

#include <glm/glm.hpp>
#include <string>

struct CameraObject {
    std::string name = "Main Camera";
    Transform transform;
    float field_of_view_degrees = 45.0f;
    float near_plane = 0.1f;
    float far_plane = 100.0f;

    glm::mat4 view_matrix() const;
    glm::mat4 projection_matrix(float aspect_ratio) const;
};
