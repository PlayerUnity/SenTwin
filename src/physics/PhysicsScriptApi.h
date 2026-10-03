#pragma once

#include "PhysicsTypes.h"

namespace nexus::physics {

enum class PhysicsForceMode : std::uint32_t {
    Force, Acceleration, Impulse, VelocityChange
};
enum class PhysicsScriptCommandType : std::uint32_t {
    SetLinearVelocity, SetAngularVelocity, AddForce, AddTorque,
    MovePosition, MoveRotation, WakeUp, Sleep,
    SetMass, SetUseGravity, SetKinematic
};

struct PhysicsRigidbodyState {
    PhysicsBodyHandle body;
    ColliderInstanceId collider;
    PhysicsGeneration generation;
    float mass = 1.0f;
    bool use_gravity = true;
    bool is_kinematic = false;
    PhysicsVelocity velocity;
};

struct PhysicsScriptCommand {
    GameObjectId game_object_id;
    PhysicsGeneration generation;
    PhysicsScriptCommandType type = PhysicsScriptCommandType::AddForce;
    PhysicsForceMode force_mode = PhysicsForceMode::Force;
    float vector[4] = {};
    float scalar = 0.0f;
    bool flag = false;
};

struct PhysicsRaycastHit {
    bool hit = false;
    PhysicsBodyHandle body;
    GameObjectId game_object_id;
    ColliderInstanceId collider_id;
    float point[3] = {};
    float normal[3] = {};
    float distance = 0.0f;
};

// Callback-scoped gateway; implementers must not persist a Scene or Component
// address in an asynchronous request. The managed side sees values and IDs.
class IRuntimePhysics {
public:
    virtual ~IRuntimePhysics() = default;
    virtual const PhysicsWorldScope& scope() const noexcept = 0;
    virtual PhysicsGeneration generation() const noexcept = 0;
    virtual bool object_exists(const GameObjectId&) const = 0;
    virtual bool collider_exists(const GameObjectId&, ColliderInstanceId) const = 0;
    virtual PhysicsResult read_rigidbody(const GameObjectId&,
        PhysicsRigidbodyState&) const = 0;
    virtual PhysicsResult submit(const PhysicsScriptCommand&) = 0;
    virtual PhysicsResult raycast(const float origin[3],
        const float direction[3], float max_distance,
        PhysicsRaycastHit&) const = 0;
};

} // namespace nexus::physics
