#pragma once
#include "../runtime/RuntimeSceneSwitch.h"
#include <cstdint>
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>
namespace sentwin::player {
using sentwin::runtime::SceneSwitchRequestId;
using sentwin::runtime::SceneSwitchPhase;
using sentwin::runtime::scene_switch_phase_name;
using sentwin::runtime::SceneSwitchCode;
using sentwin::runtime::SceneSwitchResult;
struct PlayerRuntimeIdentitySnapshot {
    std::string active_scene_uuid, behavior_scene_uuid, physics_scene_uuid, ui_scene_uuid;
    std::uint64_t play = 0, epoch = 0, physics_generation = 0;
    bool consistent = false;
};
enum class SceneCommitCheckpoint { BeforeCandidateBuild, BeforeExit, AfterExit, AfterPublication, AfterRuntimeStart };
using SceneCommitObserver = std::function<void(SceneCommitCheckpoint)>;

enum class ScenePrepareCheckpoint { BeforeRead, AfterRead, AfterValidation, BeforePublish, Finished };
// Optional observation seam for controlled CPU tests. Runs on the worker and
// must obey the same CPU-only/no-current-Scene rule as preparation itself.
using ScenePrepareObserver = std::function<void(ScenePrepareCheckpoint, std::stop_token)>;
}
