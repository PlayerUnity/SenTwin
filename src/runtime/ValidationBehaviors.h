#pragma once

#include "RuntimeBehaviorRegistry.h"

namespace sentwin::runtime {

inline constexpr const char* kMoverBehaviorTypeId =
    "sentwin.runtime.builtin_validation.mover";
inline constexpr const char* kMoverMoveSpeedProperty = "move_speed";
inline constexpr const char* kMoverDirectionProperty = "direction";
inline constexpr const char* kMoverLocalSpaceProperty = "local_space";
inline constexpr const char* kMoverUseInputAxisProperty = "use_input_axis";

inline constexpr const char* kSpawnerBehaviorTypeId =
    "sentwin.runtime.builtin_validation.spawner";
inline constexpr const char* kSpawnerSpawnOnStartProperty = "spawn_on_start";
inline constexpr const char* kSpawnerSpawnIntervalProperty = "spawn_interval";
inline constexpr const char* kSpawnerMaxCountProperty = "max_count";

RuntimeBehaviorRegistryResult register_builtin_validation_behaviors(
    RuntimeBehaviorRegistry& registry);

} // namespace sentwin::runtime
