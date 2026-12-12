#pragma once

#include "SceneViewPresentation.h"
#include <cstdint>
#include <optional>

struct GLFWwindow;

class EditorCamera {
public:
    struct PointerInput {
        glm::dvec2 position{};
        std::optional<glm::vec2> captured_delta;
        bool right_down = false;
        bool middle_down = false;
        bool hand_down = false;
    };

    void update(
        GLFWwindow* window,
        bool viewport_hovered,
        float delta_time,
        float mouse_wheel_delta,
        bool hand_tool_active,
        float aspect_ratio,
        const sentwin::editor::scene_view::FocusTarget* focus = nullptr,
        std::uint64_t scene_lifetime = 0);
    void apply_pointer_motion(const PointerInput& input);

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
    enum class DragMode { None, Rotate, CapturedPan, HandPan };

    glm::vec3 forward() const;
    void start_framing(const sentwin::editor::scene_view::FocusTarget&, float aspect_ratio);
    void advance_framing(float delta_time);
    void dolly(float wheel, const glm::vec3& direction);
    void update_clip_planes();

private:
    glm::vec3 position_{0.0f, 0.0f, 3.0f};
    glm::vec3 up_{0.0f, 1.0f, 0.0f};

    float yaw_ = 0.0f;
    float pitch_ = 0.0f;
    float fly_speed_ = 2.5f;
    float field_of_view_degrees_ = 45.0f;
    float near_plane_ = 0.1f;
    // Industrial/digital-twin scenes routinely exceed the small 100 m
    // range used by the original prototype camera.
    float far_plane_ = 100000.0f;

    glm::dvec2 last_cursor_{};
    DragMode last_drag_ = DragMode::None;
    bool focus_transition_active_ = false;
    glm::vec3 focus_start_position_{0.0f};
    glm::vec3 focus_target_position_{0.0f};
    std::optional<Aabb> framed_bounds_;
    std::uint64_t scene_lifetime_ = 0;
    float focus_elapsed_seconds_ = 0.0f;
};
