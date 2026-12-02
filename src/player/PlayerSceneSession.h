#pragma once
#include "PlayerRuntimeContext.h"
#include "PlayerScenePreparation.h"
#include "../core/ProjectContext.h"
#include "../scene/Transform.h"
#include "../scene/GameObjectId.h"
#include "../runtime/RuntimeBehavior.h"
#include <optional>
#include <memory>
#include <cstddef>
#include <cstdint>
namespace sentwin::core { class ResourceWorkAdmission; }
namespace sentwin::input { struct InputDeviceState; class InputSystem; }
class Scene;
namespace sentwin::player {
// Resolves only an enabled Scene UUID from the existing package Scene table.
// Verifies the read-only package index/data; never accepts a name or disk path.
// Does not load/replace a Scene or start runtime services. Output is unchanged on failure.
PlayerStartupResult resolve_player_scene_path(const PlayerRuntimeContext&,
    std::string_view scene_uuid, std::filesystem::path& output);
// Owns one published Scene. No Editor, project bootstrap, import or save APIs.
class PlayerSceneSession final {
public:
    PlayerSceneSession();
    explicit PlayerSceneSession(std::shared_ptr<sentwin::core::ResourceWorkAdmission>, ScenePrepareObserver = {});
    ~PlayerSceneSession();
    // Owner-thread APIs. One active request; replacement only at the explicit frame boundary.
    SceneSwitchResult request_scene_switch(std::string_view scene_uuid);
    SceneSwitchResult scene_switch_status() const;
    SceneSwitchResult last_scene_commit() const;
    bool cancel_scene_switch(SceneSwitchRequestId);
    // Nonblocking mailbox pump. Acceptance uses the renderer's existing active
    // ResourceCommitBudget; without a frame binding the candidate stays pending.
    void pump_scene_preparation();
    // Called by the renderer after this frame is presented, inside its existing
    // commit budget. No-op from Runtime callbacks/Tick or without a frame binding.
    // retire_renderer must drop borrowed CPU pointers, not wait or clear GPU caches.
    void advance_scene_switch_at_frame_boundary(const std::function<void()>& retire_renderer = {});
    void notify_scene_frame_presented(std::uint64_t scene_scope);
    const std::string& active_scene_uuid() const noexcept;
    PlayerRuntimeIdentitySnapshot runtime_identity() const;
    bool scene_switch_failed_after_commit() const noexcept;
    void set_scene_commit_observer(SceneCommitObserver);
    void set_behavior_trace_observer(std::function<void(std::string_view)>);
    PlayerSceneSession(const PlayerSceneSession&) = delete;
    PlayerSceneSession& operator=(const PlayerSceneSession&) = delete;
    PlayerStartupResult load(const PlayerRuntimeContext&, const std::filesystem::path& user_data_root);
    PlayerStartupResult start();
    // The synchronous input host must outlive this session's shutdown.
    PlayerStartupResult start(sentwin::input::InputSystem&);
    bool pause_runtime() noexcept;
    bool resume_runtime() noexcept;
    bool step_runtime() noexcept;
    void tick(const sentwin::input::InputDeviceState&, float delta, unsigned width, unsigned height);
    void publish_camera_output(unsigned width, unsigned height, bool ready) noexcept;
    void shutdown() noexcept;
    void stop_runtime() noexcept;
    std::size_t object_count() const noexcept;
    bool running() const noexcept;
    std::uint64_t completed_physics_steps() const noexcept;
    std::optional<Transform> local_transform(const GameObjectId&) const;
    std::uint64_t contact_event_count() const noexcept;
    // Stable, value-only gateway; mutations commit at the next safe Tick boundary.
    sentwin::runtime::RuntimeGameObjectCreateResult create_runtime_game_object(
        const sentwin::runtime::RuntimeGameObjectCreateRequest&);
    sentwin::runtime::RuntimeBehaviorResult submit_runtime_mutation(
        const sentwin::runtime::RuntimeMutationRequest&);
    std::uint64_t play_session_generation() const noexcept;
    std::uint64_t runtime_epoch() const noexcept;
    // Synchronous renderer binding only; valid until shutdown. Never capture in jobs.
    Scene& render_scene();
    const sentwin::core::ProjectContext& data_context() const;
private:
    void stop_scene_runtime() noexcept;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
std::filesystem::path player_user_data_root(const PlayerRuntimeContext&);
sentwin::core::ProjectContext make_player_data_context(const PlayerRuntimeContext&,
    const std::filesystem::path& user_data_root);
}
