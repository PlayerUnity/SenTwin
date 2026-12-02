#include "EditorCamera.h"
#include "SceneViewPresentation.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>

void EditorCamera::update(
    GLFWwindow* window,
    bool viewport_hovered,
    float delta_time,
    float mouse_wheel_delta,
    bool hand_tool_active,
    bool focus_requested,
    const glm::vec3* focus_position,
    float focus_radius) {
    if (window == nullptr) return;

    if (focus_requested && focus_position != nullptr) {
        const float safe_radius = std::max(focus_radius, 0.25f);
        const float half_fov = glm::radians(field_of_view_degrees_) * 0.5f;
        const float framing_distance =
            safe_radius / std::max(std::tan(half_fov), 0.1f) * 1.25f;
        focus_start_position_ = position_;
        focus_target_position_ = *focus_position - forward() *
            std::max(framing_distance, safe_radius * 1.5f);
        fly_speed_ = std::clamp(safe_radius * 0.5f, 0.1f, 80.0f);
        focus_elapsed_seconds_ = 0.0f;
        focus_transition_active_ = true;
    }

    // Match the short ease-out fly-to used by Infernux. This only changes
    // editor camera pose; Scene objects and authoring data stay untouched.
    if (focus_transition_active_) {
        constexpr float duration_seconds = 0.5f;
        focus_elapsed_seconds_ += std::clamp(delta_time, 0.0f, 0.1f);
        const float linear = std::min(
            focus_elapsed_seconds_ / duration_seconds, 1.0f);
        const float remaining = 1.0f - linear;
        const float eased = 1.0f - remaining * remaining * remaining;
        position_ = focus_start_position_ +
            (focus_target_position_ - focus_start_position_) * eased;
        update_target();
        if (linear >= 1.0f) focus_transition_active_ = false;
    }

    if (!viewport_hovered) {
        has_last_cursor_ = false;
        return;
    }

    double cursor_x = 0.0;
    double cursor_y = 0.0;
    glfwGetCursorPos(window, &cursor_x, &cursor_y);

    bool right_mouse_down =
        glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
    const bool middle_mouse_down =
        glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_MIDDLE) == GLFW_PRESS;
    const bool hand_mouse_down =
        hand_tool_active &&
        glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
    const bool pan_mouse_down = middle_mouse_down || hand_mouse_down;
    if (pan_mouse_down || right_mouse_down || mouse_wheel_delta != 0.0f)
        focus_transition_active_ = false;

    glm::vec3 view_forward = forward();
    glm::vec3 right = glm::normalize(glm::cross(
        view_forward,
        glm::vec3(0.0f, 1.0f, 0.0f)));
    const glm::vec3 camera_up =
        glm::normalize(glm::cross(right, view_forward));

    if (pan_mouse_down) {
        if (has_last_cursor_) {
            const float delta_x =
                static_cast<float>(cursor_x - last_cursor_x_);
            const float delta_y =
                static_cast<float>(cursor_y - last_cursor_y_);
            const float pan_speed =
                std::max(fly_speed_, 1.0f) * 0.0025f;
            position_ -= right * delta_x * pan_speed;
            position_ += camera_up * delta_y * pan_speed;
        }
        last_cursor_x_ = cursor_x;
        last_cursor_y_ = cursor_y;
        has_last_cursor_ = true;
    } else if (right_mouse_down) {
        if (has_last_cursor_) {
            double delta_x = cursor_x - last_cursor_x_;
            double delta_y = cursor_y - last_cursor_y_;
            yaw_ += static_cast<float>(delta_x) * 0.006f;
            pitch_ -= static_cast<float>(delta_y) * 0.006f;
            pitch_ = std::clamp(pitch_, -1.45f, 1.45f);
        }

        last_cursor_x_ = cursor_x;
        last_cursor_y_ = cursor_y;
        has_last_cursor_ = true;
    } else {
        has_last_cursor_ = false;
    }

    view_forward = forward();
    right = glm::normalize(glm::cross(
        view_forward,
        glm::vec3(0.0f, 1.0f, 0.0f)));

    if (right_mouse_down && mouse_wheel_delta != 0.0f) {
        fly_speed_ = sentwin::editor::scene_view::adjusted_fly_speed(fly_speed_, mouse_wheel_delta);
    } else if (mouse_wheel_delta != 0.0f) {
        position_ += view_forward * mouse_wheel_delta * std::max(fly_speed_, 1.0f) * 0.35f;
    }

    float move_speed = fly_speed_ * delta_time;
    if (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
        glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS) {
        move_speed *= 3.0f;
    }

    if (right_mouse_down) {
        if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS) {
            position_ += view_forward * move_speed;
        }
        if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS) {
            position_ -= view_forward * move_speed;
        }
        if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS) {
            position_ += right * move_speed;
        }
        if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS) {
            position_ -= right * move_speed;
        }
    }

    update_target();
}

glm::mat4 EditorCamera::view_matrix() const {
    return glm::lookAt(position_, target_, up_);
}

glm::mat4 EditorCamera::projection_matrix(float aspect_ratio) const {
    glm::mat4 projection = glm::perspective(
        glm::radians(field_of_view_degrees_),
        aspect_ratio,
        near_plane_,
        far_plane_);

    projection[1][1] *= -1.0f;
    return projection;
}

void EditorCamera::set_pose(
    const glm::vec3& position,
    float yaw_radians,
    float pitch_radians) {
    position_ = position;
    focus_transition_active_ = false;
    yaw_ = yaw_radians;
    pitch_ = std::clamp(pitch_radians, -1.45f, 1.45f);
    has_last_cursor_ = false;
    update_target();
}

glm::vec3 EditorCamera::forward() const {
    glm::vec3 value{
        std::sin(yaw_) * std::cos(pitch_),
        std::sin(pitch_),
        -std::cos(yaw_) * std::cos(pitch_)
    };

    return glm::normalize(value);
}

void EditorCamera::update_target() {
    target_ = position_ + forward();
}
