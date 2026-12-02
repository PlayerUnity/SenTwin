#pragma once

#include "PhysicsTypes.h"

#include <cstdint>
#include <vector>

namespace sentwin::physics {

enum class PhysicsContactEventType : std::uint8_t {
    CollisionEnter, CollisionStay, CollisionExit,
    TriggerEnter, TriggerStay, TriggerExit
};

// Play-session values only. Neither the worker callback nor a Behavior keeps
// a Scene, component, managed object, or Jolt body address.
struct PhysicsContactEvent {
    PhysicsWorldScope scope;
    PhysicsGeneration physics_generation;
    PhysicsContactEventType type = PhysicsContactEventType::CollisionEnter;
    PhysicsBodyHandle body_a, body_b;
    GameObjectId game_object_a, game_object_b;
    ColliderInstanceId collider_a, collider_b;
    std::uint32_t subshape_a = 0, subshape_b = 0;
    float contact_point[3] = {};
    float normal[3] = {}; // from A toward B
    float relative_velocity[3] = {}; // B minus A
    bool is_trigger = false;
};

enum class PhysicsContactSampleKind : std::uint8_t { Touch, Removed };
struct PhysicsContactSample {
    PhysicsContactSampleKind kind = PhysicsContactSampleKind::Touch;
    PhysicsBodyHandle body_a, body_b;
    std::uint32_t subshape_a = 0, subshape_b = 0;
    float contact_point[3] = {};
    float normal[3] = {};
    float relative_velocity[3] = {};
    bool is_trigger = false;
};

struct PhysicsContactSamples {
    std::vector<PhysicsContactSample> values;
    std::uint32_t dropped = 0;
};

} // namespace sentwin::physics
