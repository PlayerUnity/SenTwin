#pragma once

#include "PhysicsWorld.h"

#include <memory>
#include <vector>

namespace sentwin::physics {

// A Play Session owns this object. No Scene or Component pointer crosses a tick.
// Until Collider components exist, bodies may only be created by test clients.
class PhysicsRuntimeSession final {
public:
    explicit PhysicsRuntimeSession(PhysicsWorldScope scope,
        std::unique_ptr<IPhysicsBackend> backend = {});
    PhysicsRuntimeSession(const PhysicsRuntimeSession&) = delete;
    PhysicsRuntimeSession& operator=(const PhysicsRuntimeSession&) = delete;

    PhysicsResult initialize(const PhysicsSettings& settings = {});
    PhysicsResult queue_velocity(const PhysicsWorldScope& scope,
        PhysicsGeneration generation, PhysicsBodyHandle body,
        const PhysicsVelocity& velocity);
    PhysicsResult queue_force(const PhysicsWorldScope& scope,
        PhysicsGeneration generation, PhysicsBodyHandle body,
        const float force[3]);
    PhysicsResult queue_script_command(const PhysicsWorldScope& scope,
        PhysicsGeneration generation, PhysicsBodyHandle body,
        const PhysicsScriptCommand& command);
    PhysicsResult fixed_step(const PhysicsWorldScope& scope,
        PhysicsGeneration generation, float fixed_delta);
    std::vector<PhysicsContactEvent> take_contact_events(
        const PhysicsWorldScope& scope, PhysicsGeneration generation);
    PhysicsResult shutdown();

    [[nodiscard]] PhysicsGeneration generation() const noexcept { return generation_; }
    [[nodiscard]] const PhysicsWorldScope& scope() const noexcept { return world_.scope(); }
    [[nodiscard]] PhysicsWorld& world() noexcept { return world_; }
    [[nodiscard]] const PhysicsWorld& world() const noexcept { return world_; }
    [[nodiscard]] std::uint64_t completed_steps() const noexcept { return completed_steps_; }

private:
    struct VelocityCommand { PhysicsBodyHandle body; PhysicsVelocity velocity; };
    struct ForceCommand { PhysicsBodyHandle body; float force[3]; };
    struct ScriptCommand { PhysicsBodyHandle body; PhysicsScriptCommand command; };
    [[nodiscard]] bool accepts(const PhysicsWorldScope& scope,
        PhysicsGeneration generation) const noexcept;
    PhysicsWorld world_;
    PhysicsGeneration generation_;
    std::vector<VelocityCommand> pending_velocity_;
    std::vector<ForceCommand> pending_force_;
    std::vector<ScriptCommand> pending_script_;
    std::uint64_t completed_steps_ = 0;
    bool accepting_ = false;
};

} // namespace sentwin::physics
