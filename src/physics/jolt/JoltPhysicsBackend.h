#pragma once

#include "../IPhysicsBackend.h"

#include <memory>

namespace sentwin::physics {

// The public header deliberately contains no Jolt symbol or native body pointer.
class JoltPhysicsBackend final : public IPhysicsBackend {
public:
    JoltPhysicsBackend();
    ~JoltPhysicsBackend() override;
    JoltPhysicsBackend(const JoltPhysicsBackend&) = delete;
    JoltPhysicsBackend& operator=(const JoltPhysicsBackend&) = delete;

    PhysicsResult initialize(const PhysicsSettings& settings) override;
    PhysicsResult shutdown() override;
    PhysicsBodyCreateResult create_body(const PhysicsBodyDescriptor& descriptor) override;
    PhysicsResult destroy_body(PhysicsBodyHandle handle) override;
    PhysicsResult set_body_pose(PhysicsBodyHandle handle, const PhysicsPose& pose) override;
    PhysicsResult get_body_pose(PhysicsBodyHandle handle, PhysicsPose& pose) const override;
    PhysicsResult set_velocity(PhysicsBodyHandle handle, const PhysicsVelocity& velocity) override;
    PhysicsResult get_velocity(PhysicsBodyHandle handle, PhysicsVelocity& velocity) const override;
    PhysicsResult apply_force(PhysicsBodyHandle handle,
        const float vector[3], PhysicsForceMode mode, bool torque,
        float fixed_delta) override;
    PhysicsResult set_awake(PhysicsBodyHandle handle, bool awake) override;
    PhysicsResult raycast(const float origin[3], const float direction[3],
        float max_distance, LayerMask layer_mask, bool include_triggers,
        PhysicsRaycastHit& hit) const override;
    PhysicsResult add_force(PhysicsBodyHandle handle, const float force[3]) override;
    PhysicsResult update_body_settings(PhysicsBodyHandle handle,
        const PhysicsBodyDescriptor& descriptor) override;
    PhysicsResult is_body_sleeping(PhysicsBodyHandle handle, bool& sleeping) const override;
    PhysicsResult step(float fixed_delta) override;
    PhysicsContactSamples drain_contact_samples() override;
    PhysicsResult reset() override;
    [[nodiscard]] bool body_valid(PhysicsBodyHandle handle) const override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sentwin::physics
