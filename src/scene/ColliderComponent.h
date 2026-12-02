#pragma once

#include "Component.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>

// One SenTwin world unit is one metre. Colliders store authoring data only;
// PhysicsBodyHandle and backend objects belong to a Play Session, not here.
class ColliderComponent : public Component {
public:
    static constexpr float kMinimumExtent = 0.001f;
    static constexpr std::uint32_t kMaximumLayer = 31;

    [[nodiscard]] bool enabled() const noexcept { return enabled_; }
    [[nodiscard]] const glm::vec3& center() const noexcept { return center_; }
    [[nodiscard]] bool is_trigger() const noexcept { return is_trigger_; }
    [[nodiscard]] std::uint32_t layer() const noexcept { return layer_; }
    [[nodiscard]] bool contact_enabled() const noexcept { return contact_enabled_; }
    [[nodiscard]] float friction() const noexcept { return friction_; }
    [[nodiscard]] float restitution() const noexcept { return restitution_; }

    void set_enabled(bool value) noexcept { enabled_ = value; }
    bool set_center(const glm::vec3& value) noexcept {
        if (!finite(value)) return false;
        center_ = value;
        return true;
    }
    void set_is_trigger(bool value) noexcept { is_trigger_ = value; }
    bool set_layer(std::uint32_t value) noexcept {
        if (value > kMaximumLayer) return false;
        layer_ = value;
        return true;
    }
    void set_contact_enabled(bool value) noexcept { contact_enabled_ = value; }
    bool set_friction(float value) noexcept {
        if (!std::isfinite(value) || value < 0.0f || value > 1.0f) return false;
        friction_ = value;
        return true;
    }
    bool set_restitution(float value) noexcept {
        if (!std::isfinite(value) || value < 0.0f || value > 1.0f) return false;
        restitution_ = value;
        return true;
    }

    [[nodiscard]] static bool finite(const glm::vec3& value) noexcept {
        return std::isfinite(value.x) && std::isfinite(value.y) &&
            std::isfinite(value.z);
    }
    [[nodiscard]] static bool valid_size(const glm::vec3& value) noexcept {
        return finite(value) &&
            value.x >= kMinimumExtent && value.y >= kMinimumExtent &&
            value.z >= kMinimumExtent;
    }
    [[nodiscard]] static bool valid_radius(float value) noexcept {
        return std::isfinite(value) && value >= kMinimumExtent;
    }

protected:
    explicit ColliderComponent(ComponentType type) : Component(type) {}
    void copy_common_to(ColliderComponent& target) const noexcept {
        target.enabled_ = enabled_;
        target.center_ = center_;
        target.is_trigger_ = is_trigger_;
        target.layer_ = layer_;
        target.contact_enabled_ = contact_enabled_;
        target.friction_ = friction_;
        target.restitution_ = restitution_;
    }

private:
    bool enabled_ = true;
    glm::vec3 center_{0.0f};
    bool is_trigger_ = false;
    std::uint32_t layer_ = 0;
    bool contact_enabled_ = true;
    float friction_ = 0.2f;
    float restitution_ = 0.0f;
};

class BoxColliderComponent final : public ColliderComponent {
public:
    BoxColliderComponent() : ColliderComponent(ComponentType::BoxCollider) {}
    [[nodiscard]] const glm::vec3& size() const noexcept { return size_; }
    bool set_size(const glm::vec3& value) noexcept {
        if (!valid_size(value)) return false;
        size_ = value;
        return true;
    }
    std::unique_ptr<Component> clone() const override {
        auto result = std::make_unique<BoxColliderComponent>();
        copy_common_to(*result);
        result->size_ = size_;
        return result;
    }
private:
    glm::vec3 size_{1.0f};
};

class SphereColliderComponent final : public ColliderComponent {
public:
    SphereColliderComponent() : ColliderComponent(ComponentType::SphereCollider) {}
    [[nodiscard]] float radius() const noexcept { return radius_; }
    bool set_radius(float value) noexcept {
        if (!valid_radius(value)) return false;
        radius_ = value;
        return true;
    }
    std::unique_ptr<Component> clone() const override {
        auto result = std::make_unique<SphereColliderComponent>();
        copy_common_to(*result);
        result->radius_ = radius_;
        return result;
    }
private:
    float radius_ = 0.5f;
};

// Deterministic primitive sizing; never turns a mirrored scale into a negative
// Jolt shape. A sphere uses the largest absolute world-scale axis.
inline std::optional<glm::vec3> box_world_half_extents(
    const glm::vec3& size, const glm::vec3& world_scale) noexcept {
    if (!ColliderComponent::valid_size(size) ||
        !ColliderComponent::finite(world_scale)) return std::nullopt;
    const glm::vec3 extent = glm::abs(size * world_scale) * 0.5f;
    if (!ColliderComponent::valid_size(extent)) return std::nullopt;
    return extent;
}

inline std::optional<float> sphere_world_radius(
    float radius, const glm::vec3& world_scale) noexcept {
    if (!ColliderComponent::valid_radius(radius) ||
        !ColliderComponent::finite(world_scale)) return std::nullopt;
    const glm::vec3 absolute = glm::abs(world_scale);
    const float result = radius * std::max({absolute.x, absolute.y, absolute.z});
    if (!ColliderComponent::valid_radius(result)) return std::nullopt;
    return result;
}
