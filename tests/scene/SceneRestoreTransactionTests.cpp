#include "editor/PlayModeIdentity.h"
#include "scene/Scene.h"
#include "scene/SceneAuthoringSnapshot.h"
#include "scene/SceneRestoreTransaction.h"
#include "scene/BehaviorComponent.h"
#include "scene/MeshRendererComponent.h"
#include "core/Log.h"
#include "scene/ModelComponent.h"
#include "scene/TransformComponent.h"
#include "scene/UICanvasComponent.h"
#include "scene/UIRectComponent.h"
#include "editor/SceneRevisionState.h"
#include "physics/PhysicsRuntimeSession.h"

#include <iostream>
#include <filesystem>
#include <algorithm>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

} // namespace

int main() {
    Log::init(std::filesystem::temp_directory_path() /
        "SenTwinSceneRestoreTransactionTestLogs");
    using namespace sentwin::editor;
    using namespace sentwin::scene;
    bool passed = true;

    // Model drop ordering must survive the real Scene snapshot path, not just
    // a command resolver that stores snapshots without applying hierarchy.
    Scene placement_scene;
    auto p=placement_scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty);
    passed &= require(placement_scene.restore_game_object_snapshot(p),"Cannot create drop parent");
    auto first=placement_scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty,p.id);
    auto second=placement_scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty,p.id);
    passed &= require(placement_scene.restore_game_object_snapshot(first) && placement_scene.restore_game_object_snapshot(second),"Cannot create drop siblings");
    auto dropped=placement_scene.make_game_object_snapshot(GameObjectSnapshotKind::Model,p.id);
    dropped.name="地形 1009";
    dropped.model=ModelComponentSnapshot{AssetHandle{}};
    dropped.sibling_index=1;
    passed &= require(placement_scene.restore_game_object_snapshot(dropped),"Cannot create dropped model");
    passed &= require(placement_scene.game_object(p.id)->children()==std::vector<GameObjectId>{first.id,dropped.id,second.id},"Drop insertion used global container index instead of sibling index");
    auto saved_drop=placement_scene.capture_game_object_subtree(dropped.id);
    passed &= require(saved_drop && saved_drop->sibling_index==1 && placement_scene.remove_game_object_for_command(dropped.id) &&
        placement_scene.restore_game_object_snapshot(*saved_drop),"Drop snapshot removal/restore failed");
    passed &= require(placement_scene.game_object(p.id)->children()==std::vector<GameObjectId>{first.id,dropped.id,second.id},"Drop sibling order changed after snapshot restore");
    auto root_drop=placement_scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty);
    root_drop.sibling_index=0;
    passed &= require(placement_scene.restore_game_object_snapshot(root_drop) &&
        placement_scene.query_hierarchy_location(root_drop.id)->sibling_index==0,"Root insertion ordering failed");
    // Reparented hierarchy order must survive the actual disk format as well.
    passed &= require(placement_scene.reparent_game_object({first.id,{},0,true}).has_value() &&
        placement_scene.reparent_game_object({second.id,p.id,0,true}).has_value(),"Cannot prepare reordered Scene persistence fixture");
    const auto hierarchy_file=std::filesystem::temp_directory_path()/
        ("hierarchy-drag-"+p.id.value())/"Order.scene";
    passed &= require(placement_scene.save_to_file(hierarchy_file),"Cannot save reordered hierarchy");
    Scene reopened_hierarchy;
    passed &= require(reopened_hierarchy.load_from_file(hierarchy_file) && reopened_hierarchy.game_object(p.id) &&
        reopened_hierarchy.game_object(p.id)->children()==placement_scene.game_object(p.id)->children() &&
        reopened_hierarchy.query_hierarchy_location(first.id)==placement_scene.query_hierarchy_location(first.id) &&
        reopened_hierarchy.query_hierarchy_location(root_drop.id)==placement_scene.query_hierarchy_location(root_drop.id),
        "Scene save/reopen changed reparented hierarchy sibling order");
    std::filesystem::remove(hierarchy_file);
    std::filesystem::remove(hierarchy_file.parent_path());

    Scene subtree_scene;
    auto existing = subtree_scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty);
    auto existing_child = subtree_scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty, existing.id);
    auto trailing = subtree_scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty);
    passed &= require(subtree_scene.restore_game_object_snapshot(existing) &&
        subtree_scene.restore_game_object_snapshot(existing_child) &&
        subtree_scene.restore_game_object_snapshot(trailing), "Cannot create interleaved Scene roots");

    GameObjectSubtreeSnapshot subtree;
    subtree.root_id = GameObjectId::generate();
    subtree.root.id = subtree.root_id;
    subtree.root.name = "Repeated Part";
    TransformSnapshot root_transform;
    root_transform.local.position = {12, 0, 0};
    subtree.root.components.emplace_back(root_transform);
    auto& part = subtree.root.children.emplace_back();
    part.id = GameObjectId::generate();
    part.parent_id = subtree.root_id;
    part.name = subtree.root.name;
    TransformSnapshot part_transform;
    part_transform.local.position = {3, 0, 0};
    part.components.emplace_back(part_transform);
    const auto restored = restore_subtree(subtree_scene, subtree, {}, 2);
    const auto* child_object = subtree_scene.game_object(part.id);
    const auto* child_transform = child_object ? child_object->component<TransformComponent>() : nullptr;
    const auto subtree_location = subtree_scene.query_hierarchy_location(subtree.root_id);
    passed &= require(restored.success && child_object && child_object->name() == subtree.root.name &&
        subtree_location && subtree_location->sibling_index == 2 &&
        child_transform && child_transform->world_transform()[3].x == 15.f,
        "Subtree restore must preserve repeated names, root sibling index and child world transform");

    Scene idle_scene;
    idle_scene.create_empty_scene();
    (void)idle_scene.extract_render_data();
    const std::uint64_t idle_generation =
        idle_scene.content_generation();
    for (int frame = 0; frame < 8; ++frame) {
        idle_scene.update(1.0f / 60.0f);
        (void)idle_scene.extract_render_data();
    }
    passed &= require(
        idle_scene.content_generation() == idle_generation,
        "An unchanged Scene advanced its render generation every frame");
    auto* idle_camera = idle_scene.game_object_for_camera();
    passed &= require(idle_camera != nullptr,
        "Empty Scene has no camera for render generation regression");
    if (idle_camera != nullptr) {
        idle_camera->component<TransformComponent>()->local_position().x +=
            1.0f;
        idle_scene.update(1.0f / 60.0f);
        passed &= require(
            idle_scene.content_generation() > idle_generation,
            "A real camera move did not advance the Scene generation");
    }

    Scene scene;
    GameObject& authored = scene.create_game_object("Authored");
    authored.add_component<TransformComponent>(
        Transform{{3.0f, 4.0f, 5.0f}});
    authored.add_component<ModelComponent>(
        AssetHandle{"model-authoring-uuid"}, nullptr);
    authored.add_component<UICanvasComponent>();
    authored.add_component<UIRectComponent>();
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
    const ViewDisplaySettings authored_display{ToneMapping::FilmicFit, 2.5f};
    scene.set_display_settings(authored_display);
    passed &= require(capture_authoring_snapshot(scene, snapshot).success(),
        "Could not capture authoring snapshot");

    PlayIdentityModel identities;
    passed &= require(identities.begin_authoring_scope({"scene-doc"}).success() &&
            identities.begin_play_session().success() &&
            identities.begin_exit_play().success(),
        "Could not establish Play exit identity");

    scene.begin_play_runtime(7, 9);
    const ViewDisplaySettings runtime_display{ToneMapping::FilmicFit, -3.0f};
    scene.set_display_settings(runtime_display);
    scene.game_object(authored_id)->set_name("Runtime mutation");
    scene.game_object(authored_id)->component<TransformComponent>()->
        local_transform().set_euler_degrees(glm::vec3(0.0f, 90.0f, 0.0f));
    auto runtime_canvas = scene.game_object(authored_id)->component<UICanvasComponent>()->data();
    runtime_canvas.sort_order = 99;
    scene.game_object(authored_id)->component<UICanvasComponent>()->set_data(runtime_canvas);
    auto runtime_rect = scene.game_object(authored_id)->component<UIRectComponent>()->data();
    runtime_rect.anchored_position.x = 250.0f;
    scene.game_object(authored_id)->component<UIRectComponent>()->set_data(runtime_rect);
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
            scene.display_settings() == authored_display &&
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
            scene.display_settings() == runtime_display &&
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
            scene.game_object(authored_id)->component<UICanvasComponent>()->data().sort_order == 0 &&
            scene.game_object(authored_id)->component<UIRectComponent>()->data().anchored_position.x == 0.0f &&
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

    // A rendered object with a Behavior must be visible again after Stop.
    // Commit extracts render data before finalize rebinds UUID resources.
    Scene primitive_scene;
    GameObject& rotating_cube = primitive_scene.create_primitive_object(
        PrimitiveMeshType::Cube);
    const GameObjectId rotating_id = rotating_cube.id();
    const glm::vec3 rotating_authoring_position =
        rotating_cube.component<TransformComponent>()->local_transform().position;
    rotating_cube.add_component<BehaviorComponent>(
        BehaviorTypeId{"sentwin.builtin.rotator"});
    SceneAuthoringSnapshot primitive_snapshot;
    passed &= require(capture_authoring_snapshot(
            primitive_scene, primitive_snapshot).success(),
        "Could not capture a rendered Behavior object");
    PlayIdentityModel primitive_identities;
    passed &= require(primitive_identities.begin_authoring_scope(
            {"primitive-scene"}).success() &&
            primitive_identities.begin_play_session().success(),
        "Could not enter primitive Play identity");
    primitive_scene.begin_play_runtime(7, 9);
    // Until formal Collider components exist, a test descriptor exercises the
    // runtime-only pose path without creating a Scene command or revision.
    sentwin::editor::SceneRevisionState primitive_revision;
    primitive_revision.initialize_clean();
    sentwin::physics::PhysicsRuntimeSession primitive_physics({
        "test-project", {"primitive-scene"}, PlaySessionGeneration(9), RuntimeEpoch(7)});
    passed &= require(primitive_physics.initialize().success(),
        "Primitive test PhysicsWorld could not enter Play");
    sentwin::physics::PhysicsBodyDescriptor primitive_body;
    primitive_body.motion = sentwin::physics::PhysicsMotionType::Dynamic;
    primitive_body.pose.position[1] = 3.0f;
    const auto primitive_handle = primitive_physics.world().create_body(
        {rotating_id, {1}}, primitive_body);
    passed &= require(primitive_handle.result.success() &&
            primitive_physics.fixed_step(primitive_physics.scope(),
                primitive_physics.generation(), 1.0f / 60.0f).success(),
        "Runtime test Body failed to advance a fixed physics step");
    sentwin::physics::PhysicsPose primitive_pose;
    passed &= require(primitive_physics.world().get_body_pose(
            primitive_handle.handle, primitive_pose).success(),
        "Runtime test Body pose could not be read");
    Transform runtime_physics_transform = rotating_cube.component<TransformComponent>()->
        local_transform();
    runtime_physics_transform.position = {primitive_pose.position[0],
        primitive_pose.position[1], primitive_pose.position[2]};
    passed &= require(primitive_scene.set_runtime_game_object_transform(
            rotating_id, runtime_physics_transform) &&
            !primitive_revision.is_modified() &&
            primitive_revision.current_state_id() == primitive_revision.saved_state_id(),
        "Runtime physics pose dirtied the Authoring Scene revision");
    (void)primitive_physics.shutdown();
    rotating_cube.component<TransformComponent>()->local_transform().
        set_euler_degrees(glm::vec3(0.0f, 90.0f, 0.0f));
    passed &= require(primitive_identities.begin_exit_play().success(),
        "Could not stop primitive Play identity");
    primitive_scene.begin_stop_runtime(8);
    SceneRestoreTransaction primitive_restore(
        primitive_scene, primitive_identities);
    passed &= require(primitive_restore.prepare(primitive_snapshot).success() &&
            primitive_restore.commit().success() &&
            primitive_restore.finalize().success(),
        "Could not restore rendered Behavior object");
    const auto& restored_data = primitive_scene.extract_render_data();
    const auto restored_mesh = std::find_if(restored_data.mesh_renderers.begin(),
        restored_data.mesh_renderers.end(), [&](const auto& data) {
            return data.game_object_id == rotating_id;
        });
    const auto* restored_object = primitive_scene.game_object(rotating_id);
    passed &= require(restored_object &&
            restored_object->component<BehaviorComponent>() &&
            restored_object->component<TransformComponent>() &&
            glm::abs(restored_object->component<TransformComponent>()->
                local_transform().rotation.y) < 0.001f &&
            restored_mesh != restored_data.mesh_renderers.end() &&
            restored_mesh->mesh_ready && restored_mesh->active &&
            restored_mesh->world_bounds.valid(),
        "Stop retained the Behavior object but left its mesh invisible");
    passed &= require(!primitive_revision.is_modified() &&
            restored_object->component<TransformComponent>()->
                local_transform().position == rotating_authoring_position,
        "Stop did not restore Authoring Transform after runtime Physics pose");

    // A real Scene commonly groups many rendered Behaviors under empty roots.
    Scene grouped_scene;
    GameObject& group = grouped_scene.create_game_object("Group");
    group.add_component<TransformComponent>();
    std::vector<GameObjectId> child_ids;
    for (int index = 0; index < 12; ++index) {
        auto& child = grouped_scene.create_primitive_object(
            PrimitiveMeshType::Cube);
        child.add_component<BehaviorComponent>(
            BehaviorTypeId{"sentwin.builtin.rotator"});
        child_ids.push_back(child.id());
        passed &= require(grouped_scene.set_game_object_parent_at(
                child.id(), group.id(), static_cast<std::size_t>(index)),
            "Could not parent a Behavior child");
    }
    SceneAuthoringSnapshot grouped_snapshot;
    passed &= require(capture_authoring_snapshot(
            grouped_scene, grouped_snapshot).success(),
        "Could not capture grouped Behavior objects");
    PlayIdentityModel grouped_identities;
    passed &= require(grouped_identities.begin_authoring_scope(
            {"grouped-scene"}).success() &&
            grouped_identities.begin_play_session().success(),
        "Could not enter grouped Play identity");
    grouped_scene.begin_play_runtime(9, 11);
    for (const auto& id : child_ids)
        grouped_scene.game_object(id)->component<TransformComponent>()->
            local_transform().set_euler_degrees(glm::vec3(0.0f, 80.0f, 0.0f));
    passed &= require(grouped_identities.begin_exit_play().success(),
        "Could not stop grouped Play identity");
    grouped_scene.begin_stop_runtime(10);
    SceneRestoreTransaction grouped_restore(grouped_scene, grouped_identities);
    passed &= require(grouped_restore.prepare(grouped_snapshot).success() &&
            grouped_restore.commit().success() &&
            grouped_restore.finalize().success(),
        "Could not restore grouped Behavior objects");
    for (int frame = 0; frame < 120; ++frame) grouped_scene.update(1.0f / 60.0f);
    const auto& grouped_render = grouped_scene.extract_render_data();
    std::size_t ready = 0;
    for (const auto& mesh : grouped_render.mesh_renderers)
        ready += mesh.active && mesh.mesh_ready && mesh.world_bounds.valid();
    passed &= require(grouped_scene.game_objects().size() == 13 && ready == 12,
        "Grouped Behavior children disappeared after Play Stop");

    Log::shutdown();
    return passed ? 0 : 1;
}
