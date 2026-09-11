#include "editor/PlayModeIdentity.h"
#include "scene/Scene.h"
#include "scene/SceneAuthoringSnapshot.h"
#include "scene/SceneRestoreTransaction.h"
#include "scene/ModelComponent.h"
#include "scene/TransformComponent.h"

#include <iostream>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

} // namespace

int main() {
    using namespace nexus::editor;
    using namespace nexus::scene;
    bool passed = true;

    Scene scene;
    GameObject& authored = scene.create_game_object("Authored");
    authored.add_component<TransformComponent>(
        Transform{{3.0f, 4.0f, 5.0f}});
    authored.add_component<ModelComponent>(
        AssetHandle{"model-authoring-uuid"}, nullptr);
    const GameObjectId authored_id = authored.id();
    scene.begin_play_runtime(7, 9);
    passed &= require(scene.runtime_updates_enabled() &&
            scene.runtime_epoch() == 7 &&
            scene.play_session_generation() == 9,
        "Scene did not enter its Runtime update session");
    scene.update(0.01f);
    passed &= require(scene.runtime_tick_count() == 1,
        "Playing Scene did not execute its frame Runtime Tick");
    passed &= require(scene.pause_runtime(),
        "Playing Scene could not pause Runtime updates");
    scene.update(0.25f);
    const std::uint64_t paused_tick_count = scene.runtime_tick_count();
    passed &= require(paused_tick_count == 1,
        "Paused Scene continued ticking");
    passed &= require(scene.step_runtime(1.0f / 60.0f) &&
            scene.runtime_tick_count() == paused_tick_count + 1,
        "Step did not execute exactly one fixed Runtime Tick");
    scene.update(0.25f);
    passed &= require(scene.runtime_tick_count() == paused_tick_count + 1,
        "Step left continuous Runtime ticking enabled");
    passed &= require(scene.resume_runtime(),
        "Paused Scene could not resume Runtime updates");
    scene.update(0.01f);
    passed &= require(scene.runtime_tick_count() == paused_tick_count + 2,
        "Resumed Scene did not continue Runtime ticking");
    const std::uint64_t before_stop_ticks = scene.runtime_tick_count();
    const std::uint64_t before_stop_lifetime = scene.lifetime_generation();
    (void)scene.queue_model_reference_runtime(authored_id);
    const std::uint64_t before_stop_model_request =
        scene.model_runtime_generation(authored_id);
    scene.begin_stop_runtime(8);
    scene.update(1.0f);
    passed &= require(!scene.runtime_updates_enabled() &&
            !scene.runtime_requests_allowed() &&
            scene.runtime_stop_requested() && scene.runtime_epoch() == 8 &&
            scene.runtime_tick_count() == before_stop_ticks,
        "Immediate Stop barrier allowed an extra Runtime Tick");
    passed &= require(scene.lifetime_generation() > before_stop_lifetime &&
            scene.model_runtime_generation(authored_id) >
                before_stop_model_request &&
            scene.queue_model_reference_runtime(authored_id) == 0,
        "Immediate Stop did not expire and reject Runtime requests");
    scene.cancel_play_runtime_enter();
    passed &= require(!scene.runtime_updates_enabled() &&
            scene.play_session_generation() == 0,
        "Failed Play Enter did not cancel Scene Runtime updates");
    SceneAuthoringSnapshot snapshot;
    passed &= require(capture_authoring_snapshot(scene, snapshot).success(),
        "Could not capture authoring snapshot");

    PlayIdentityModel identities;
    passed &= require(identities.begin_authoring_scope({"scene-doc"}).success() &&
            identities.begin_play_session().success() &&
            identities.begin_exit_play().success(),
        "Could not establish Play exit identity");

    scene.begin_play_runtime(7, 9);
    scene.game_object(authored_id)->set_name("Runtime mutation");
    scene.game_object(authored_id)->component<TransformComponent>()->
        local_transform().set_euler_degrees(glm::vec3(0.0f, 90.0f, 0.0f));
    const GameObjectId runtime_created_id =
        GameObjectId::from_string("runtime:9:1");
    passed &= require(scene.create_runtime_game_object(
            runtime_created_id, "Runtime Created", {}, Transform{}, true),
        "Could not create a Runtime-only GameObject");
    const std::uint64_t runtime_lifetime = scene.lifetime_generation();
    const std::uint64_t runtime_model_generation =
        scene.model_runtime_generation(authored_id);
    int rebuilt = 0;
    int requested = 0;
    int retired = 0;
    SceneRestoreNotification received;
    SceneRestoreCallbacks callbacks;
    callbacks.scene_data_rebuilt = [&](const auto& notification) {
        ++rebuilt;
        received = notification;
    };
    callbacks.runtime_resources_requested = [&](const auto&) { ++requested; };
    callbacks.previous_runtime_retired = [&](const auto&) { ++retired; };

    SceneRestoreTransaction rollback_transaction(
        scene, identities, callbacks);
    passed &= require(rollback_transaction.prepare(snapshot).success(),
        "Prepare failed");
    passed &= require(
        scene.game_object(authored_id)->name() == "Runtime mutation",
        "Prepare modified the active Scene");
    passed &= require(rollback_transaction.commit().success() &&
            scene.game_object(authored_id)->name() == "Authored" &&
            glm::abs(scene.game_object(authored_id)->
                component<TransformComponent>()->local_transform().rotation.y) <
                0.001f &&
            scene.game_object(runtime_created_id) == nullptr &&
            scene.lifetime_generation() > runtime_lifetime &&
            scene.model_runtime_generation(authored_id) == 0 &&
            scene.extract_render_data().generation == scene.content_generation(),
        "Commit did not publish candidate data without early Runtime requests");
    passed &= require(rollback_transaction.rollback().success() &&
            scene.game_object(authored_id)->name() == "Runtime mutation" &&
            scene.game_object(authored_id)->component<TransformComponent>()->
                local_transform().rotation.y > 0.70f &&
            scene.game_object(runtime_created_id) != nullptr &&
            scene.lifetime_generation() == runtime_lifetime &&
            scene.model_runtime_generation(authored_id) ==
                runtime_model_generation,
        "Rollback did not restore the complete Runtime Scene state");
    passed &= require(rebuilt == 0 && requested == 0 && retired == 0,
        "Rollback transaction notified external systems before finalize");

    SceneRestoreTransaction transaction(scene, identities, callbacks);
    passed &= require(transaction.prepare(snapshot).success() &&
            transaction.commit().success() && transaction.finalize().success(),
        "Prepare/commit/finalize sequence failed");
    passed &= require(transaction.phase() == SceneRestorePhase::Finalized &&
            scene.game_object(authored_id)->name() == "Authored" &&
            glm::abs(scene.game_object(authored_id)->
                component<TransformComponent>()->local_transform().rotation.y) <
                0.001f &&
            scene.game_object(runtime_created_id) == nullptr &&
            scene.model_runtime_generation(authored_id) > 0,
        "Finalize did not retain data and request restored Runtime resources");
    passed &= require(rebuilt == 1 && requested == 1 && retired == 1 &&
            received.scene_identity.value == "scene-doc" &&
            received.runtime_epoch == identities.runtime_epoch() &&
            received.render_generation == identities.render_generation(),
        "Restore notifications did not carry stable identity/generations");
    passed &= require(!identities.play_session_active() &&
            !identities.exit_started(),
        "Finalize did not complete the Play identity transition");

    SceneAuthoringSnapshot invalid = snapshot;
    invalid.game_objects.push_back(invalid.game_objects.front());
    SceneRestoreTransaction invalid_transaction(scene, identities);
    const auto invalid_result = invalid_transaction.prepare(invalid);
    passed &= require(
        invalid_result.status == SceneRestoreStatus::InvalidSnapshot &&
            scene.game_object(authored_id)->name() == "Authored",
        "Invalid snapshot changed the current Scene");

    return passed ? 0 : 1;
}
