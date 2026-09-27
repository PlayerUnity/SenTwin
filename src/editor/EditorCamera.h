#pragma once

#include <glm/glm.hpp>

struct GLFWwindow;

class EditorCamera {
public:
    void update(
        GLFWwindow* window,
        bool viewport_hovered,
        float delta_time,
        float mouse_wheel_delta,
        bool hand_tool_active,
        bool focus_requested,
        const glm::vec3* focus_position,
        float focus_radius = 1.0f);

    glm::mat4 view_matrix() const;
    glm::mat4 projection_matrix(float aspect_ratio) const;
    const glm::vec3& position() const { return position_; }
    float yaw_radians() const { return yaw_; }
    float pitch_radians() const { return pitch_; }
    float fly_speed() const { return fly_speed_; }
    float field_of_view_degrees() const { return field_of_view_degrees_; }
    float near_plane() const { return near_plane_; }
    float far_plane() const { return far_plane_; }
    void set_pose(
        const glm::vec3& position,
        float yaw_radians,
        float pitch_radians);

private:
    glm::vec3 forward() const;
    void update_target();

private:
    glm::vec3 position_{0.0f, 0.0f, 3.0f};
    glm::vec3 target_{0.0f, 0.0f, 0.0f};
    glm::vec3 up_{0.0f, 1.0f, 0.0f};

    float yaw_ = 0.0f;
    float pitch_ = 0.0f;
    float distance_ = 3.0f;
    float fly_speed_ = 2.5f;
    float field_of_view_degrees_ = 45.0f;
    float near_plane_ = 0.1f;
    // Industrial/digital-twin scenes routinely exceed the small 100 m
    // range used by the original prototype camera.
    float far_plane_ = 100000.0f;

    double last_cursor_x_ = 0.0;
    double last_cursor_y_ = 0.0;
    bool has_last_cursor_ = false;
    bool focus_transition_active_ = false;
    glm::vec3 focus_start_position_{0.0f};
    glm::vec3 focus_target_position_{0.0f};
    float focus_elapsed_seconds_ = 0.0f;
};
