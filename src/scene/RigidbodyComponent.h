#pragma once

#include "Component.h"

#include <glm/glm.hpp>

#include <cmath>
#include <memory>

// Persistent authoring data only. PhysicsBodyHandle is owned by the Play Session.
enum class RigidbodyMotionType : std::uint8_t { Dynamic, Kinematic };
enum class RigidbodyInterpolation : std::uint8_t { None, Interpolate };
enum class RigidbodyCollisionDetection : std::uint8_t { Discrete, Continuous };

class RigidbodyComponent final : public Component {
public:
    RigidbodyComponent() : Component(ComponentType::Rigidbody) {}

    RigidbodyMotionType motion_type() const noexcept { return motion_type_; }
    float mass() const noexcept { return mass_; }
    bool use_gravity() const noexcept { return use_gravity_; }
    float linear_damping() const noexcept { return linear_damping_; }
    float angular_damping() const noexcept { return angular_damping_; }
    const glm::vec3& initial_linear_velocity() const noexcept { return initial_linear_velocity_; }
    const glm::vec3& initial_angular_velocity() const noexcept { return initial_angular_velocity_; }
    bool freeze_rotation() const noexcept { return freeze_rotation_; }
    bool enabled() const noexcept { return enabled_; }
    bool allow_sleep() const noexcept { return allow_sleep_; }
    bool is_sleeping() const noexcept { return is_sleeping_; }
    RigidbodyInterpolation interpolation() const noexcept { return interpolation_; }
    RigidbodyCollisionDetection collision_detection() const noexcept { return collision_detection_; }
    float max_linear_velocity() const noexcept { return max_linear_velocity_; }
    float max_angular_velocity() const noexcept { return max_angular_velocity_; }

    static bool finite(const glm::vec3& value) noexcept {
        return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
    }
    static bool valid_mass(float value) noexcept {
        return std::isfinite(value) && value >= 0.001f && value <= 1000000.0f;
    }
    static bool valid_damping(float value) noexcept {
        return std::isfinite(value) && value >= 0.0f && value <= 1000.0f;
    }
    bool set_motion_type(RigidbodyMotionType value) noexcept {
        if (value != RigidbodyMotionType::Dynamic && value != RigidbodyMotionType::Kinematic)
            return false;
        motion_type_ = value;
        return true;
    }
    bool set_mass(float value) noexcept {
        if (!valid_mass(value)) return false;
        mass_ = value;
        return true;
    }
    void set_use_gravity(bool value) noexcept { use_gravity_ = value; }
    bool set_linear_damping(float value) noexcept {
        if (!valid_damping(value)) return false;
        linear_damping_ = value;
        return true;
    }
    bool set_angular_damping(float value) noexcept {
        if (!valid_damping(value)) return false;
        angular_damping_ = value;
        return true;
    }
    bool set_initial_linear_velocity(const glm::vec3& value) noexcept {
        if (!finite(value)) return false;
        initial_linear_velocity_ = value;
        return true;
    }
    bool set_initial_angular_velocity(const glm::vec3& value) noexcept {
        if (!finite(value)) return false;
        initial_angular_velocity_ = value;
        return true;
    }
    void set_freeze_rotation(bool value) noexcept { freeze_rotation_ = value; }
    void set_enabled(bool value) noexcept { enabled_ = value; }
    void set_allow_sleep(bool value) noexcept { allow_sleep_ = value; }
    void set_runtime_sleeping(bool value) noexcept { is_sleeping_ = value; }
    bool set_interpolation(RigidbodyInterpolation value) noexcept {
        if (value != RigidbodyInterpolation::None && value != RigidbodyInterpolation::Interpolate) return false;
        interpolation_ = value;
        return true;
    }
    bool set_collision_detection(RigidbodyCollisionDetection value) noexcept {
        if (value != RigidbodyCollisionDetection::Discrete &&
            value != RigidbodyCollisionDetection::Continuous) return false;
        collision_detection_ = value;
        return true;
    }
    static bool valid_max_velocity(float value) noexcept {
        return std::isfinite(value) && value > 0.0f && value <= 100000.0f;
    }
    bool set_max_linear_velocity(float value) noexcept {
        if (!valid_max_velocity(value)) return false;
        max_linear_velocity_ = value;
        return true;
    }
    bool set_max_angular_velocity(float value) noexcept {
        if (!valid_max_velocity(value)) return false;
        max_angular_velocity_ = value;
        return true;
    }

    std::unique_ptr<Component> clone() const override {
        auto result = std::make_unique<RigidbodyComponent>();
        result->motion_type_ = motion_type_;
        result->mass_ = mass_;
        result->use_gravity_ = use_gravity_;
        result->linear_damping_ = linear_damping_;
        result->angular_damping_ = angular_damping_;
        result->initial_linear_velocity_ = initial_linear_velocity_;
        result->initial_angular_velocity_ = initial_angular_velocity_;
        result->freeze_rotation_ = freeze_rotation_;
        result->enabled_ = enabled_;
        result->allow_sleep_ = allow_sleep_;
        result->interpolation_ = interpolation_;
        result->collision_detection_ = collision_detection_;
        result->max_linear_velocity_ = max_linear_velocity_;
        result->max_angular_velocity_ = max_angular_velocity_;
        return result;
    }

private:
    RigidbodyMotionType motion_type_ = RigidbodyMotionType::Dynamic;
    float mass_ = 1.0f;
    bool use_gravity_ = true;
    float linear_damping_ = 0.05f;
    float angular_damping_ = 0.05f;
    glm::vec3 initial_linear_velocity_{0.0f}; // metres per second
    glm::vec3 initial_angular_velocity_{0.0f}; // radians per second
    bool freeze_rotation_ = false;
    bool enabled_ = true;
    bool allow_sleep_ = true;
    bool is_sleeping_ = false; // Play-only state, never serialized or cloned.
    RigidbodyInterpolation interpolation_ = RigidbodyInterpolation::None;
    RigidbodyCollisionDetection collision_detection_ = RigidbodyCollisionDetection::Discrete;
    float max_linear_velocity_ = 500.0f; // m/s, Jolt default
    float max_angular_velocity_ = 47.12389f; // rad/s, Jolt default
};
