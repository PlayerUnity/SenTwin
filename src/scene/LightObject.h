#pragma once

#include "GameObjectId.h"
#include "Transform.h"

#include <glm/glm.hpp>
#include <cstdint>
#include <string>

enum class LightType {
    Directional
};

struct LightObject {
    GameObjectId game_object_id;
    std::string name = "Directional Light";
    bool active = true;
    LightType type = LightType::Directional;
    Transform transform;
    glm::vec3 color{1.0f, 0.96f, 0.84f};
    float intensity = 1.0f;
    bool cast_shadows = true;
    float shadow_strength = 1.0f;
    float shadow_bias = 0.001f;
    float shadow_normal_bias = 0.02f;
    float shadow_distance = 100.0f;
    std::uint32_t shadow_resolution = 2048;
};
