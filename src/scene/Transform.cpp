#include "Transform.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

glm::mat4 Transform::matrix() const {
    glm::mat4 transform = glm::mat4(1.0f);

    transform = glm::translate(transform, position);
    transform *= glm::mat4_cast(rotation);
    transform = glm::scale(transform, scale);

    return transform;
}

glm::vec3 Transform::euler_radians() const {
    return glm::eulerAngles(rotation);
}

glm::vec3 Transform::euler_degrees() const {
    return glm::degrees(euler_radians());
}

bool Transform::set_from_matrix(const glm::mat4& matrix) {
    position = glm::vec3(matrix[3]);
    glm::mat3 rotation_matrix(matrix);
    scale = glm::vec3(
        glm::length(rotation_matrix[0]),
        glm::length(rotation_matrix[1]),
        glm::length(rotation_matrix[2]));
    if (scale.x < 1.0e-7f ||
        scale.y < 1.0e-7f ||
        scale.z < 1.0e-7f) {
        return false;
    }
    rotation_matrix[0] /= scale.x;
    rotation_matrix[1] /= scale.y;
    rotation_matrix[2] /= scale.z;
    if (glm::determinant(rotation_matrix) < 0.0f) {
        scale.x = -scale.x;
        rotation_matrix[0] = -rotation_matrix[0];
    }
    set_rotation(glm::quat_cast(rotation_matrix));
    return true;
}

void Transform::set_euler_radians(const glm::vec3& radians) {
    set_rotation(glm::quat(radians));
}

void Transform::set_euler_degrees(const glm::vec3& degrees) {
    set_euler_radians(glm::radians(degrees));
}

void Transform::set_rotation(const glm::quat& quaternion) {
    rotation = glm::normalize(quaternion);
}
