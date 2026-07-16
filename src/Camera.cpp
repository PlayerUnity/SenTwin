#include "Camera.h"

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtc/matrix_transform.hpp>

Camera::Camera() = default;

glm::mat4 Camera::view_matrix() const {
    return glm::lookAt(position_, target_, up_);
}

glm::mat4 Camera::projection_matrix(float aspect_ratio) const {
    glm::mat4 projection = glm::perspective(
        glm::radians(field_of_view_degrees_),
        aspect_ratio,
        near_plane_,
        far_plane_);

    projection[1][1] *= -1.0f;
    return projection;
}

void Camera::set_position(const glm::vec3& position) {
    position_ = position;
}

void Camera::set_target(const glm::vec3& target) {
    target_ = target;
}
