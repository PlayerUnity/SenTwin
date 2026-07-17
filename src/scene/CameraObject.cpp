#include "CameraObject.h"

#include <glm/gtc/matrix_transform.hpp>

glm::mat4 CameraObject::view_matrix() const {
    glm::mat4 rotation = glm::mat4_cast(glm::conjugate(transform.rotation));

    glm::vec3 forward = glm::normalize(glm::vec3(rotation * glm::vec4(0.0f, 0.0f, -1.0f, 0.0f)));
    glm::vec3 up = glm::normalize(glm::vec3(rotation * glm::vec4(0.0f, 1.0f, 0.0f, 0.0f)));

    return glm::lookAt(
        transform.position,
        transform.position + forward,
        up);
}

glm::mat4 CameraObject::projection_matrix(float aspect_ratio) const {
    glm::mat4 projection = glm::perspective(
        glm::radians(field_of_view_degrees),
        aspect_ratio,
        near_plane,
        far_plane);

    projection[1][1] *= -1.0f;
    return projection;
}
