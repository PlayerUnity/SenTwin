#include "EditorCamera.h"
#include "../input/GLFWPlatformInputBackend.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>

namespace {
constexpr float default_near_plane = 0.1f;
constexpr float default_far_plane = 100000.0f;
constexpr float minimum_near_plane = 0.0001f;
constexpr float max_pitch = 1.45f;

bool finite(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

float valid_aspect(float aspect) {
    return std::isfinite(aspect) && aspect > 0.0f ? aspect : 1.0f;
}

float approach_gap(const Aabb& bounds, const glm::vec3& position, const glm::vec3& forward) {
    return glm::dot(bounds.center() - position, forward) - glm::dot(bounds.extent(), glm::abs(forward));
}
}

void EditorCamera::update(
    GLFWwindow* window,
    bool viewport_hovered,
    float delta_time,
    float mouse_wheel_delta,
    bool hand_tool_active,
    float aspect_ratio,
    const sentwin::editor::scene_view::FocusTarget* focus,
    std::uint64_t scene_lifetime) {
    if (window == nullptr) return;
    if (scene_lifetime_ != scene_lifetime) {
        scene_lifetime_ = scene_lifetime;
        focus_transition_active_ = false;
        framed_bounds_.reset();
    }
    if (focus) start_framing(*focus, aspect_ratio);
    advance_framing(delta_time);

    if (!viewport_hovered) {
        last_drag_ = DragMode::None;
        update_clip_planes();
        return;
    }

    const bool right_mouse_down =
        glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
    const bool middle_mouse_down =
        glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_MIDDLE) == GLFW_PRESS;
    const bool hand_mouse_down =
        hand_tool_active &&
        glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
    const bool pan_mouse_down = middle_mouse_down || hand_mouse_down;
    if (pan_mouse_down || right_mouse_down || mouse_wheel_delta != 0.0f)
        focus_transition_active_ = false;

    PointerInput pointer{
        .right_down = right_mouse_down,
        .middle_down = middle_mouse_down,
        .hand_down = hand_mouse_down,
    };
    if (const auto* backend = sentwin::input::GLFWPlatformInputBackend::from_window(window)) {
        if (const auto delta = backend->editor_captured_mouse_delta())
            pointer.captured_delta = glm::vec2(delta->x, delta->y);
    }
    if (!pointer.captured_delta && pointer.hand_down) {
        pointer.hand_down = glfwGetInputMode(window, GLFW_CURSOR) != GLFW_CURSOR_DISABLED;
        if (pointer.hand_down)
            glfwGetCursorPos(window, &pointer.position.x, &pointer.position.y);
    }
    apply_pointer_motion(pointer);

    const glm::vec3 view_forward = forward();
    const glm::vec3 right = glm::normalize(glm::cross(
        view_forward,
        glm::vec3(0.0f, 1.0f, 0.0f)));

    if (right_mouse_down && mouse_wheel_delta != 0.0f) {
        fly_speed_ = sentwin::editor::scene_view::adjusted_fly_speed(fly_speed_, mouse_wheel_delta);
    } else if (mouse_wheel_delta != 0.0f) {
        dolly(mouse_wheel_delta, view_forward);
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

    update_clip_planes();
}

void EditorCamera::start_framing(const sentwin::editor::scene_view::FocusTarget& focus, float aspect_ratio) {
    const auto& bounds = focus.bounds;
    if (!bounds.valid() || !finite(bounds.min) || !finite(bounds.max)) return;
    const auto center = bounds.center();
    auto extent = bounds.extent();
    if (!finite(center) || !finite(extent)) return;
    // A transform-only node still has a useful framing scale around its pivot.
    if (glm::length(extent) < 1.0e-6f) extent = glm::vec3(0.125f);
    const float radius = glm::length(extent);
    if (!std::isfinite(radius)) return;

    const auto direction = forward();
    const auto right = glm::normalize(glm::cross(direction, up_));
    const auto camera_up = glm::cross(right, direction);
    const float tan_y = std::tan(glm::radians(field_of_view_degrees_) * 0.5f);
    const float tan_x = tan_y * valid_aspect(aspect_ratio);
    const float clearance = std::max(0.002f, radius * 0.08f);
    float distance = clearance;
    for (int corner = 0; corner < 8; ++corner) {
        const glm::vec3 offset(extent.x * (corner & 1 ? 1.0f : -1.0f),
            extent.y * (corner & 2 ? 1.0f : -1.0f), extent.z * (corner & 4 ? 1.0f : -1.0f));
        const float framing = std::max(std::abs(glm::dot(right, offset)) / tan_x,
            std::abs(glm::dot(camera_up, offset)) / tan_y);
        distance = std::max(distance, std::max(1.15f * framing, clearance) - glm::dot(direction, offset));
    }
    if (focus.distance == sentwin::editor::scene_view::FocusDistance::Wide) distance *= 1.55f;
    const auto destination = center - direction * distance;
    if (!finite(destination)) return;

    framed_bounds_ = Aabb(center - extent, center + extent);
    focus_start_position_ = position_;
    focus_target_position_ = destination;
    fly_speed_ = std::clamp(radius * 0.5f, 0.1f, 80.0f);
    focus_elapsed_seconds_ = 0.0f;
    focus_transition_active_ = true;
}

void EditorCamera::advance_framing(float delta_time) {
    if (!focus_transition_active_) return;
    constexpr float duration_seconds = 0.5f;
    focus_elapsed_seconds_ += std::clamp(delta_time, 0.0f, 0.1f);
    const float linear = std::min(focus_elapsed_seconds_ / duration_seconds, 1.0f);
    const float remaining = 1.0f - linear;
    const float eased = 1.0f - remaining * remaining * remaining;
    position_ = glm::mix(focus_start_position_, focus_target_position_, eased);
    if (linear >= 1.0f) focus_transition_active_ = false;
}

void EditorCamera::dolly(float wheel, const glm::vec3& direction) {
    float step = wheel * std::max(fly_speed_, 1.0f) * 0.35f;
    if (framed_bounds_) {
        float hit = 0.0f;
        if (sentwin::editor::scene_view::intersect_ray_aabb(position_, direction, *framed_bounds_, hit)) {
            const float gap = std::min(hit, approach_gap(*framed_bounds_, position_, direction));
            const float clearance = std::clamp(glm::length(framed_bounds_->extent()) * 0.01f, 0.001f, 0.1f);
            step = wheel * std::max(gap * 0.2f, clearance * 0.25f);
            if (wheel > 0.0f) step = std::min(step, std::max(0.0f, gap - clearance));
        }
    }
    position_ += direction * step;
}

void EditorCamera::update_clip_planes() {
    near_plane_ = default_near_plane;
    far_plane_ = default_far_plane;
    if (!framed_bounds_) return;

    // Framing establishes a scale for the Scene camera. Keep its near-plane
    // limit while flying to other objects, including when the target is behind us.
    const auto extent = framed_bounds_->extent();
    near_plane_ = std::clamp(glm::length(extent) * 0.01f, minimum_near_plane, default_near_plane);
    const auto direction = forward();
    const float center_depth = glm::dot(framed_bounds_->center() - position_, direction);
    const float half_depth = glm::dot(extent, glm::abs(direction));
    const float far_depth = center_depth + half_depth;
    if (far_depth <= 0.0f) return;
    // The existing projection is consumed with Vulkan's zero-to-one clip
    // range. Its effective front plane is up to twice the GLM near parameter.
    near_plane_ = std::clamp((center_depth - half_depth) * 0.25f, minimum_near_plane, near_plane_);
    far_plane_ = std::max(default_far_plane, far_depth * 1.1f);
}

void EditorCamera::apply_pointer_motion(const PointerInput& input) {
    DragMode mode = DragMode::None;
    if (input.captured_delta) {
        if (input.middle_down || input.hand_down) mode = DragMode::CapturedPan;
        else if (input.right_down) mode = DragMode::Rotate;
    } else if (input.hand_down) {
        mode = DragMode::HandPan;
    }

    const DragMode previous = last_drag_;
    const glm::vec2 delta = input.captured_delta.value_or(
        glm::vec2(input.position - last_cursor_));
    last_cursor_ = input.position;
    last_drag_ = mode;
    if (mode == DragMode::None) return;
    // Hand pan uses absolute coordinates. A change between captured gestures
    // can also leave motion from the previous gesture in the current frame.
    if (mode != previous &&
        (mode == DragMode::HandPan || previous == DragMode::Rotate || previous == DragMode::CapturedPan))
        return;

    if (mode == DragMode::Rotate) {
        yaw_ += delta.x * 0.006f;
        pitch_ = std::clamp(pitch_ - delta.y * 0.006f, -max_pitch, max_pitch);
    } else {
        const glm::vec3 view_forward = forward();
        const glm::vec3 right = glm::normalize(glm::cross(view_forward, up_));
        const glm::vec3 camera_up = glm::normalize(glm::cross(right, view_forward));
        const float pan_speed = std::max(fly_speed_, 1.0f) * 0.0025f;
        position_ -= right * delta.x * pan_speed;
        position_ += camera_up * delta.y * pan_speed;
    }
}

glm::mat4 EditorCamera::view_matrix() const {
    auto view = glm::lookAt(glm::vec3(0), forward(), up_);
    view[3] = view * glm::vec4(-position_, 1.0f);
    return view;
}

glm::mat4 EditorCamera::projection_matrix(float aspect_ratio) const {
    glm::mat4 projection = glm::perspective(
        glm::radians(field_of_view_degrees_),
        valid_aspect(aspect_ratio),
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
    framed_bounds_.reset();
    yaw_ = yaw_radians;
    pitch_ = std::clamp(pitch_radians, -max_pitch, max_pitch);
    last_drag_ = DragMode::None;
    update_clip_planes();
}

glm::vec3 EditorCamera::forward() const {
    return {std::sin(yaw_) * std::cos(pitch_), std::sin(pitch_), -std::cos(yaw_) * std::cos(pitch_)};
}
