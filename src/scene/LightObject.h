#pragma once

#include "Transform.h"

#include <glm/glm.hpp>
#include <string>

enum class LightType {
    Directional
};

struct LightObject {
    std::string name = "Directional Light";
    LightType type = LightType::Directional;
    Transform transform;
    glm::vec3 color{1.0f, 0.96f, 0.84f};
    float intensity = 1.0f;
};
