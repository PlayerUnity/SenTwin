#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

struct Transform {
    glm::vec3 position{0.0f, 0.0f, 0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 scale{1.0f, 1.0f, 1.0f};

    glm::mat4 matrix() const;
    glm::vec3 euler_radians() const;
    glm::vec3 euler_degrees() const;
    bool set_from_matrix(const glm::mat4& matrix);
    void set_euler_radians(const glm::vec3& radians);
    void set_euler_degrees(const glm::vec3& degrees);
    void set_rotation(const glm::quat& quaternion);
};
