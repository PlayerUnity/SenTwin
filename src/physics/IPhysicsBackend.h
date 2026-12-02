#pragma once

#include "PhysicsSettings.h"
#include "PhysicsTypes.h"
#include "PhysicsContactEvent.h"
#include "PhysicsScriptApi.h"

namespace sentwin::physics {

struct PhysicsBodyCreateResult {
    PhysicsResult result;
    PhysicsBodyHandle handle;
};

class IPhysicsBackend {
public:
    virtual ~IPhysicsBackend() = default;
    virtual PhysicsResult initialize(const PhysicsSettings& settings) = 0;
    virtual PhysicsResult shutdown() = 0;
    virtual PhysicsBodyCreateResult create_body(
        const PhysicsBodyDescriptor& descriptor) = 0;
    virtual PhysicsResult destroy_body(PhysicsBodyHandle handle) = 0;
    virtual PhysicsResult set_body_pose(
        PhysicsBodyHandle handle, const PhysicsPose& pose) = 0;
    virtual PhysicsResult get_body_pose(
        PhysicsBodyHandle handle, PhysicsPose& pose) const = 0;
    virtual PhysicsResult set_velocity(
        PhysicsBodyHandle handle, const PhysicsVelocity& velocity) = 0;
    virtual PhysicsResult get_velocity(
        PhysicsBodyHandle handle, PhysicsVelocity& velocity) const = 0;
    virtual PhysicsResult apply_force(PhysicsBodyHandle handle,
        const float vector[3], PhysicsForceMode mode, bool torque,
        float fixed_delta) = 0;
    virtual PhysicsResult set_awake(PhysicsBodyHandle handle, bool awake) = 0;
    virtual PhysicsResult raycast(const float origin[3],
        const float direction[3], float max_distance,
        LayerMask layer_mask, bool include_triggers,
        PhysicsRaycastHit& hit) const = 0;
    virtual PhysicsResult add_force(
        PhysicsBodyHandle handle, const float force[3]) = 0;
    virtual PhysicsResult update_body_settings(
        PhysicsBodyHandle handle, const PhysicsBodyDescriptor& descriptor) = 0;
    virtual PhysicsResult is_body_sleeping(
        PhysicsBodyHandle handle, bool& sleeping) const = 0;
    virtual PhysicsResult step(float fixed_delta) = 0;
    // Only called after step joins all Jolt jobs, on the Runtime main thread.
    virtual PhysicsContactSamples drain_contact_samples() = 0;
    virtual PhysicsResult reset() = 0;
    [[nodiscard]] virtual bool body_valid(PhysicsBodyHandle handle) const = 0;
};

} // namespace sentwin::physics
