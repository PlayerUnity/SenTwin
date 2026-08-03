#pragma once

#include <glm/glm.hpp>

class Camera {
public:
    Camera();

    glm::mat4 view_matrix() const;
    glm::mat4 projection_matrix(float aspect_ratio) const;

    void set_position(const glm::vec3& position);
    void set_target(const glm::vec3& target);

private:
    glm::vec3 position_{0.0f, 0.0f, 2.0f};
    glm::vec3 target_{0.0f, 0.0f, 0.0f};
    glm::vec3 up_{0.0f, 1.0f, 0.0f};
    float field_of_view_degrees_ = 45.0f;
    float near_plane_ = 0.1f;
    float far_plane_ = 100000.0f;
};
