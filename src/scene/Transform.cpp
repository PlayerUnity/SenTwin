#include "Transform.h"

#include <glm/gtc/matrix_transform.hpp>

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

void Transform::set_euler_radians(const glm::vec3& radians) {
    set_rotation(glm::quat(radians));
}

void Transform::set_euler_degrees(const glm::vec3& degrees) {
    set_euler_radians(glm::radians(degrees));
}

void Transform::set_rotation(const glm::quat& quaternion) {
    rotation = glm::normalize(quaternion);
}
