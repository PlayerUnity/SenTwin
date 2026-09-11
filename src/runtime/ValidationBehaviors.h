#pragma once

#include "RuntimeBehaviorRegistry.h"

namespace nexus::runtime {

inline constexpr const char* kMoverBehaviorTypeId =
    "nexus.runtime.builtin_validation.mover";
inline constexpr const char* kMoverMoveSpeedProperty = "move_speed";
inline constexpr const char* kMoverDirectionProperty = "direction";
inline constexpr const char* kMoverLocalSpaceProperty = "local_space";
inline constexpr const char* kMoverUseInputAxisProperty = "use_input_axis";

inline constexpr const char* kSpawnerBehaviorTypeId =
    "nexus.runtime.builtin_validation.spawner";
inline constexpr const char* kSpawnerSpawnOnStartProperty = "spawn_on_start";
inline constexpr const char* kSpawnerSpawnIntervalProperty = "spawn_interval";
inline constexpr const char* kSpawnerMaxCountProperty = "max_count";

RuntimeBehaviorRegistryResult register_builtin_validation_behaviors(
    RuntimeBehaviorRegistry& registry);

} // namespace nexus::runtime
