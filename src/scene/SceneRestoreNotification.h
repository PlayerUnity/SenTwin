#pragma once
#include "../editor/PlayModeIdentity.h"
#include <cstdint>

namespace sentwin::scene {
struct SceneRestoreNotification {
    sentwin::editor::SceneIdentity scene_identity;
    sentwin::editor::RuntimeEpoch runtime_epoch;
    sentwin::editor::RenderGeneration render_generation;
    std::uint64_t transform_generation = 0;
    std::uint64_t material_generation = 0;
    std::uint64_t residency_generation = 0;
};
} // namespace sentwin::scene
