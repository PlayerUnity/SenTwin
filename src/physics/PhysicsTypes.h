#pragma once

#include "../runtime/RuntimeIdentity.h"
#include "../scene/GameObjectId.h"

#include <cstdint>
#include <compare>
#include <string>

namespace sentwin::physics {

using PhysicsLayer = std::uint8_t;
inline constexpr PhysicsLayer kDefaultPhysicsLayer = 0;
inline constexpr PhysicsLayer kMaximumPhysicsLayer = 31;

struct LayerMask {
    std::uint32_t bits = UINT32_MAX;
    [[nodiscard]] constexpr bool contains(PhysicsLayer layer) const noexcept {
        return layer <= kMaximumPhysicsLayer && (bits & (1u << layer)) != 0;
    }
    static constexpr LayerMask all() noexcept { return {}; }
    static constexpr LayerMask none() noexcept { return {0}; }
    static constexpr LayerMask only(PhysicsLayer layer) noexcept {
        return layer <= kMaximumPhysicsLayer ? LayerMask{1u << layer} : none();
    }
};

enum class QueryTriggerInteraction : std::uint8_t {
    UseGlobal, Ignore, Collide
};

enum class PhysicsMotionType : std::uint8_t { Static, Dynamic, Kinematic };
enum class PhysicsShapeType : std::uint8_t { Box, Sphere };
enum class PhysicsWorldStatus : std::uint8_t { Uninitialized, Ready, ShutDown };
enum class PhysicsError : std::uint8_t {
    None, NoChange, InvalidScope, InvalidDescriptor, DuplicateIdentity,
    InvalidHandle, NotInitialized, BackendFailure, InternalError
};

struct PhysicsResult {
    PhysicsError error = PhysicsError::None;
    std::string diagnostic;
    [[nodiscard]] bool success() const noexcept {
        return error == PhysicsError::None || error == PhysicsError::NoChange;
    }
};

struct PhysicsGeneration {
    std::uint64_t value = 0;
    [[nodiscard]] bool valid() const noexcept { return value != 0; }
    bool operator==(const PhysicsGeneration&) const = default;
};

struct ColliderInstanceId {
    std::uint64_t value = 0;
    [[nodiscard]] bool valid() const noexcept { return value != 0; }
    bool operator==(const ColliderInstanceId&) const = default;
};

struct PhysicsBodyHandle {
    std::uint32_t index = UINT32_MAX;
    std::uint32_t generation = 0;
    std::uint64_t world_id = 0;
    [[nodiscard]] bool valid() const noexcept {
        return index != UINT32_MAX && generation != 0 && world_id != 0;
    }
    auto operator<=>(const PhysicsBodyHandle&) const = default;
};

struct PhysicsBodyIdentity {
    GameObjectId game_object_id;
    ColliderInstanceId collider_id;
    bool operator==(const PhysicsBodyIdentity&) const = default;
};

struct PhysicsWorldScope {
    std::string project_uuid;
    sentwin::runtime::SceneIdentity scene_identity;
    sentwin::runtime::PlaySessionGeneration play_session_generation;
    sentwin::runtime::RuntimeEpoch runtime_epoch;
    [[nodiscard]] bool valid() const noexcept {
        return !project_uuid.empty() && scene_identity.valid() &&
            play_session_generation.valid() && runtime_epoch.valid();
    }
    bool operator==(const PhysicsWorldScope&) const = default;
};

// Values only: no Scene, Component, Jolt, or managed object ownership.
struct PhysicsPose {
    float position[3] = {};
    float rotation[4] = {0.0f, 0.0f, 0.0f, 1.0f}; // x,y,z,w
};

struct PhysicsVelocity {
    float linear[3] = {};
    float angular[3] = {};
};

struct PhysicsBodyDescriptor {
    PhysicsLayer layer = kDefaultPhysicsLayer;
    PhysicsMotionType motion = PhysicsMotionType::Static;
    PhysicsShapeType shape = PhysicsShapeType::Box;
    PhysicsPose pose;
    PhysicsVelocity velocity;
    float box_half_extent[3] = {0.5f, 0.5f, 0.5f};
    float sphere_radius = 0.5f;
    float shape_offset[3] = {}; // scaled Collider Center in body-local space
    float mass = 1.0f;
    float linear_damping = 0.05f;
    float angular_damping = 0.05f;
    bool use_gravity = true;
    bool freeze_rotation = false;
    bool is_trigger = false;
    float friction = 0.2f;
    float restitution = 0.0f;
    bool allow_sleep = true;
    bool continuous_collision = false;
    float max_linear_velocity = 500.0f;
    float max_angular_velocity = 47.12389f;
};


[[nodiscard]] PhysicsResult validate_body_descriptor(
    const PhysicsBodyDescriptor& descriptor) noexcept;

} // namespace sentwin::physics
