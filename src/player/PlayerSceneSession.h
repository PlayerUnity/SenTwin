#pragma once
#include "PlayerRuntimeContext.h"
#include "../core/ProjectContext.h"
#include "../scene/Transform.h"
#include "../scene/GameObjectId.h"
#include "../runtime/RuntimeBehavior.h"
#include <optional>
#include <memory>
#include <cstddef>
#include <cstdint>
namespace nexus::input { struct InputDeviceState; class InputSystem; }
class Scene;
namespace nexus::player {
// Owns one published Scene. No Editor, project bootstrap, import or save APIs.
class PlayerSceneSession final {
public:
    PlayerSceneSession();
    ~PlayerSceneSession();
    PlayerSceneSession(const PlayerSceneSession&) = delete;
    PlayerSceneSession& operator=(const PlayerSceneSession&) = delete;
    PlayerStartupResult load(const PlayerRuntimeContext&, const std::filesystem::path& user_data_root);
    PlayerStartupResult start();
    // The synchronous input host must outlive this session's shutdown.
    PlayerStartupResult start(nexus::input::InputSystem&);
    bool pause_runtime() noexcept;
    bool resume_runtime() noexcept;
    bool step_runtime() noexcept;
    void tick(const nexus::input::InputDeviceState&, float delta, unsigned width, unsigned height);
    void shutdown() noexcept;
    void stop_runtime() noexcept;
    std::size_t object_count() const noexcept;
    bool running() const noexcept;
    std::uint64_t completed_physics_steps() const noexcept;
    std::optional<Transform> local_transform(const GameObjectId&) const;
    std::uint64_t contact_event_count() const noexcept;
    // Stable, value-only gateway; mutations commit at the next safe Tick boundary.
    nexus::runtime::RuntimeGameObjectCreateResult create_runtime_game_object(
        const nexus::runtime::RuntimeGameObjectCreateRequest&);
    nexus::runtime::RuntimeBehaviorResult submit_runtime_mutation(
        const nexus::runtime::RuntimeMutationRequest&);
    std::uint64_t play_session_generation() const noexcept;
    std::uint64_t runtime_epoch() const noexcept;
    // Synchronous renderer binding only; valid until shutdown. Never capture in jobs.
    Scene& render_scene();
    const nexus::core::ProjectContext& data_context() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
std::filesystem::path player_user_data_root(const PlayerRuntimeContext&);
nexus::core::ProjectContext make_player_data_context(const PlayerRuntimeContext&,
    const std::filesystem::path& user_data_root);
}
