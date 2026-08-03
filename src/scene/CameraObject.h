#pragma once

#include "GameObjectId.h"
#include "Transform.h"

#include <glm/glm.hpp>
#include <string>

struct CameraObject {
    GameObjectId game_object_id;
    std::string name = "Main Camera";
    bool active = true;
    Transform transform;
    float field_of_view_degrees = 45.0f;
    float near_plane = 0.1f;
    float far_plane = 10000.0f;

    glm::mat4 view_matrix() const;
    glm::mat4 projection_matrix(float aspect_ratio) const;
};
