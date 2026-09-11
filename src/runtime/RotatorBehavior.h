#pragma once

#include "RuntimeBehaviorRegistry.h"

namespace nexus::runtime {

inline constexpr const char* kRotatorBehaviorTypeId =
    "nexus.builtin.rotator";
inline constexpr const char* kRotatorAngularVelocityProperty =
    "angular_velocity";
inline constexpr const char* kRotatorUseLocalSpaceProperty =
    "use_local_space";

RuntimeBehaviorRegistryResult register_builtin_runtime_behaviors(
    RuntimeBehaviorRegistry& registry);

} // namespace nexus::runtime
