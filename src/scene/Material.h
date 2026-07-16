#pragma once

#include <glm/glm.hpp>

#include <string>

struct Material {
    glm::vec3 base_color{1.0f, 1.0f, 1.0f};
    float roughness = 0.5f;
    float metallic = 0.0f;
    std::string texture_slot;
};
