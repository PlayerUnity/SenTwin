#pragma once

#include "RuntimeBehaviorRegistry.h"

namespace sentwin::runtime {

inline constexpr const char* kRotatorBehaviorTypeId =
    "sentwin.builtin.rotator";
inline constexpr const char* kRotatorAngularVelocityProperty =
    "angular_velocity";
inline constexpr const char* kRotatorUseLocalSpaceProperty =
    "use_local_space";

RuntimeBehaviorRegistryResult register_builtin_runtime_behaviors(
    RuntimeBehaviorRegistry& registry);

} // namespace sentwin::runtime
