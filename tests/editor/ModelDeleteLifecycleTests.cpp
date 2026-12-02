#include "../../src/assets/artifact/PersistentArtifactRegistry.h"
#include "../../src/assets/registry/AssetRegistry.h"
#include "../../src/editor/ModelDeleteJob.h"
#include "../../src/editor/ProjectDirectoryCache.h"
#include "../../src/core/Log.h"
#include "../../src/scene/ChunkDemandSet.h"
#include "../../src/scene/GameObjectSubtreeSnapshot.h"
#include "../../src/scene/MeshRendererComponent.h"
#include "../../src/scene/ModelComponent.h"
#include "../../src/scene/ModelRuntimeResourceReferences.h"
#include "../../src/scene/Scene.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <thread>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

bool wait_for_cache(ProjectDirectoryCache& cache) {
    for (int attempt = 0; attempt < 500; ++attempt) {
        cache.update();
        if (!cache.rebuilding()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

bool contains(
    const ProjectDirectoryCache& cache,
    const std::filesystem::path& directory,
    const std::filesystem::path& path) {
    for (const auto& entry : cache.entries(directory))
        if (entry.path.lexically_normal() == path.lexically_normal())
            return true;
    return false;
}

ModelInstanceCreateInfo model_create_info() {
    auto model = std::make_shared<sentwin::assets::ModelAsset>();
    model->handle.uuid = "model:lifecycle";
    model->name = "Lifecycle Model";
    model->root_node = 0;
    model->bounds = Aabb(glm::vec3(-1.0f), glm::vec3(1.0f));
    sentwin::assets::ModelNode root;
    root.name = "Root";
    root.source_node_path = "Root";
    model->nodes.push_back(std::move(root));
    ModelInstanceCreateInfo result;
    result.model = std::move(model);
    return result;
}

std::vector<ModelRuntimeResourceKey> runtime_resources() {
    return {
        {ModelRuntimeResourceType::Mesh, "mesh:lifecycle"},
        {ModelRuntimeResourceType::Chunk, "mesh:lifecycle", 0},
    };
}

} // namespace

int main() {
    bool passed = true;
    Log::init(std::filesystem::temp_directory_path() /
        "SenTwinModelDeleteLifecycleTestLogs");

    const auto hierarchy_nonce =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path hierarchy_root =
        std::filesystem::temp_directory_path() /
        ("sentwin-reparent-scene-" + std::to_string(hierarchy_nonce));
    const std::filesystem::path hierarchy_scene_path =
        hierarchy_root / "Hierarchy.scene";
    const std::filesystem::path migrated_scene_path =
        hierarchy_root / "HierarchyMigrated.scene";
    Scene saved_hierarchy;
    saved_hierarchy.create_empty_scene();
    GameObject& saved_root_a = saved_hierarchy.create_game_object("Root A");
    GameObject& saved_root_b = saved_hierarchy.create_game_object("Root B");
    GameObject& saved_child_a = saved_hierarchy.create_game_object("Child A");
    GameObject& saved_child_b = saved_hierarchy.create_game_object("Child B");
    saved_root_a.add_component<TransformComponent>();
    saved_root_b.add_component<TransformComponent>();
    saved_child_a.add_component<TransformComponent>();
    auto* saved_child_transform =
        saved_child_b.add_component<TransformComponent>();
    saved_child_b.add_component<ModelComponent>(
        AssetHandle{"model:reparent-save"}, nullptr);
    saved_child_transform->local_position() = glm::vec3(7.0f, 8.0f, 9.0f);
    const GameObjectId root_a_id = saved_root_a.id();
    const GameObjectId root_b_id = saved_root_b.id();
    const GameObjectId child_a_id = saved_child_a.id();
    const GameObjectId child_b_id = saved_child_b.id();
    saved_hierarchy.reparent_game_object({child_a_id, root_a_id, 0, false});
    saved_hierarchy.reparent_game_object({child_b_id, root_a_id, 0, false});
    saved_hierarchy.reparent_game_object({root_b_id, {}, 0, false});
    passed &= require(saved_hierarchy.save_to_file(hierarchy_scene_path),
        "Cannot save reordered Scene hierarchy");
    Scene reopened_hierarchy;
    passed &= require(reopened_hierarchy.load_from_file(hierarchy_scene_path),
        "Cannot reopen reordered Scene hierarchy");
    const auto reopened_root_b =
        reopened_hierarchy.query_hierarchy_location(root_b_id);
    const auto reopened_child_b =
        reopened_hierarchy.query_hierarchy_location(child_b_id);
    const auto reopened_child_a =
        reopened_hierarchy.query_hierarchy_location(child_a_id);
    const GameObject* reopened_child_object =
        reopened_hierarchy.game_object(child_b_id);
    passed &= require(
        reopened_root_b && reopened_root_b->sibling_index == 0 &&
            reopened_child_b && reopened_child_b->parent_id == root_a_id &&
            reopened_child_b->sibling_index == 0 && reopened_child_a &&
            reopened_child_a->sibling_index == 1 && reopened_child_object &&
            reopened_child_object->component<TransformComponent>() &&
            reopened_child_object->component<TransformComponent>()
                    ->local_position() == glm::vec3(7.0f, 8.0f, 9.0f) &&
            reopened_child_object->component<ModelComponent>() &&
            reopened_child_object->component<ModelComponent>()
                    ->model_ref().uuid == "model:reparent-save",
        "Scene reopen lost hierarchy, Local Transform, or resource UUID");

    nlohmann::json legacy_hierarchy;
    {
        std::ifstream input(hierarchy_scene_path);
        input >> legacy_hierarchy;
    }
    legacy_hierarchy["version"] = 4;
    for (auto& object : legacy_hierarchy["game_objects"])
        object.erase("sibling_index");
    {
        std::ofstream output(hierarchy_scene_path, std::ios::trunc);
        output << legacy_hierarchy.dump(2);
    }
    Scene legacy_reopened;
    passed &= require(
        legacy_reopened.load_from_file(hierarchy_scene_path) &&
            legacy_reopened.requires_save_migration() &&
            legacy_reopened.save_to_file(migrated_scene_path),
        "Legacy Scene hierarchy migration was not marked as persistent work");
    nlohmann::json migrated_hierarchy;
    {
        std::ifstream input(migrated_scene_path);
        input >> migrated_hierarchy;
    }
    bool all_locations_explicit = migrated_hierarchy.value("version", 0) == 6;
    for (const auto& object : migrated_hierarchy["game_objects"])
        all_locations_explicit &= object.contains("sibling_index");
    passed &= require(all_locations_explicit,
        "Legacy Scene first save did not write explicit hierarchy order");
    std::error_code hierarchy_cleanup_error;
    std::filesystem::remove_all(hierarchy_root, hierarchy_cleanup_error);

    // Reparent invalidation is instance-local: moving one Model GameObject
    // updates its root/node/chunk bounds and RenderProxy, while the unrelated
    // shared instance and resource identities remain untouched.
    Scene reparent_scene;
    ModelInstance* moved_model =
        reparent_scene.create_model_instance(model_create_info());
    ModelInstance* static_model =
        reparent_scene.create_model_instance(model_create_info());
    GameObject& model_parent =
        reparent_scene.create_game_object_for_snapshot(
            "Model Parent", GameObjectId::generate(), 0);
    auto* model_parent_transform =
        model_parent.add_component<TransformComponent>();
    model_parent_transform->local_position() = glm::vec3(5.0f, 2.0f, 0.0f);
    reparent_scene.notify_game_object_changed(model_parent.id());
    GameObject* moved_object =
        reparent_scene.game_object_for_model(moved_model);
    const uint64_t moved_generation_before = moved_model->update_generation();
    const uint64_t static_generation_before = static_model->update_generation();
    const glm::mat4 model_node_local_before =
        moved_model->nodes().front().local_transform;
    const AssetHandle moved_model_ref_before =
        moved_object->component<ModelComponent>()->model_ref();
    const uint64_t scene_generation_before =
        reparent_scene.extract_render_data().generation;
    const auto move_plan = reparent_scene.reparent_game_object({
        moved_object->id(), model_parent.id(), 0, false});
    if (move_plan) reparent_scene.notify_game_object_reparented(*move_plan);
    const SceneRenderData& reparent_render_data =
        reparent_scene.extract_render_data();
    const auto moved_proxy = std::find_if(
        reparent_render_data.models.begin(), reparent_render_data.models.end(),
        [&](const ModelRenderProxy& proxy) {
            return proxy.game_object_id == moved_object->id();
        });
    passed &= require(
        move_plan && moved_model->update_generation() > moved_generation_before &&
            static_model->update_generation() == static_generation_before &&
            moved_model->nodes().front().local_transform ==
                model_node_local_before &&
            moved_object->component<ModelComponent>()->model_ref().uuid ==
                moved_model_ref_before.uuid &&
            reparent_scene.model_instances().size() == 2 &&
            reparent_scene.model_instances()[0].get() == moved_model &&
            reparent_scene.model_instances()[1].get() == static_model &&
            reparent_render_data.generation > scene_generation_before &&
            moved_proxy != reparent_render_data.models.end() &&
            !moved_proxy->nodes.empty() &&
            moved_proxy->source_update_generation ==
                moved_model->update_generation(),
        "Reparent invalidation rebuilt unrelated runtime state or lost proxy updates");
    const uint64_t no_change_generation = reparent_scene.content_generation();
    const auto no_change = reparent_scene.reparent_game_object({
        moved_object->id(), model_parent.id(), 0, true});
    if (no_change) reparent_scene.notify_game_object_reparented(*no_change);
    passed &= require(
        no_change && no_change->kind ==
            sentwin::scene::GameObjectReparentKind::NoChange &&
            reparent_scene.content_generation() == no_change_generation,
        "NoChange Reparent invalidated SceneRenderData");

    // Scene deletion: deleting one shared instance must retain the other;
    // deleting the last instance must detach it and leave no Scene demand.
    Scene scene;
    size_t before_observer_calls = 0;
    scene.set_model_instance_deletion_observer(
        [&](bool before, Scene::ModelInstanceDeletionContext& context,
            double) {
            if (!before) return;
            ++before_observer_calls;
            context.cleanup_queued = 1;
        });
    std::string scene_error;
    ModelInstance* first =
        scene.create_model_instance(model_create_info(), &scene_error);
    ModelInstance* second =
        scene.create_model_instance(model_create_info(), &scene_error);
    passed &= require(
        first != nullptr && second != nullptr &&
            scene.model_instances().size() == 2,
        "Scene did not create two shared Model instances");
    passed &= require(
        scene.remove_model_instance(first) &&
            scene.model_instances().size() == 1 &&
            scene.model_instances().front().get() == second,
        "Deleting one shared Model instance affected the remaining instance");
    passed &= require(
        scene.remove_model_instances("model:lifecycle", false) == 1 &&
            scene.model_instances().empty() &&
            before_observer_calls == 2 &&
            scene.take_last_model_cleanup_queued() == 1,
        "Deleting the final Model instance did not complete Scene detach");

    // Deleting the disk asset is different from deleting a Scene object: the
    // persistent UUID and GameObject must survive as a Missing Model.
    ModelInstance* missing_instance =
        scene.create_model_instance(model_create_info(), &scene_error);
    const GameObject* missing_owner =
        scene.game_object_for_model(missing_instance);
    const GameObjectId missing_owner_id = missing_owner
        ? missing_owner->id() : GameObjectId{};
    passed &= require(
        missing_instance != nullptr && missing_owner_id.valid() &&
            scene.remove_model_instances("model:lifecycle", true) == 1,
        "Asset deletion could not RuntimeDetach the Model instance");
    const GameObject* retained_missing_object =
        scene.game_object(missing_owner_id);
    const ModelComponent* missing_component = retained_missing_object
        ? retained_missing_object->component<ModelComponent>() : nullptr;
    passed &= require(
        missing_component != nullptr &&
            missing_component->model_ref().uuid == "model:lifecycle" &&
            missing_component->runtime_instance() == nullptr,
        "Asset deletion removed the GameObject or lost its Missing Model UUID");

    // Explicit references model deletion while an upload is still pending.
    ModelRuntimeResourceReferenceTracker references;
    references.set_owner_references(
        ModelRuntimeReferenceClass::Instance, "instance:a",
        runtime_resources());
    references.set_owner_references(
        ModelRuntimeReferenceClass::Instance, "instance:b",
        runtime_resources());
    references.set_owner_references(
        ModelRuntimeReferenceClass::PendingUpload, "pending:a",
        runtime_resources());
    references.remove_owner(
        ModelRuntimeReferenceClass::Instance, "instance:a");
    passed &= require(
        references.find(runtime_resources()[0]).instance_references == 1,
        "Deleting one shared instance removed all runtime references");
    references.remove_owner(
        ModelRuntimeReferenceClass::Instance, "instance:b");
    passed &= require(
        references.find(runtime_resources()[0]).pending_upload_references == 1,
        "Deleting the last instance invalidated an unfinished background upload");
    references.remove_owner(
        ModelRuntimeReferenceClass::PendingUpload, "pending:a");
    references.set_owner_references(
        ModelRuntimeReferenceClass::CacheWarm, "warm:a",
        runtime_resources());
    passed &= require(
        references.find(runtime_resources()[0]).state ==
            ModelRuntimeResourceState::Unreferenced,
        "Warm Cache incorrectly kept a deleted Model runtime-referenced");

    ChunkDemandSet demands;
    const ChunkDemandMeshKey mesh_key{"mesh:lifecycle", 1, 1};
    demands.begin_frame(1);
    demands.add(mesh_key, 8, ChunkDemandSource::SceneInstance);
    demands.begin_frame(1);
    passed &= require(
        demands.statistics().warm_cached_meshes == 1 &&
            demands.statistics().active_demand_meshes == 0 &&
            demands.statistics().chunk_candidates == 0,
        "Warm Cache participated in visibility after final Model deletion");

    // Duplicate/restore requests have an instance-local generation. Undo
    // invalidates a queued request before the Renderer consumes it, while
    // Redo reuses the stable GameObjectId with a newer generation.
    Scene loading_scene;
    const GameObjectId duplicate_id =
        GameObjectId::from_string("duplicate-loading-model");
    GameObject& loading_duplicate =
        loading_scene.create_game_object_for_snapshot(
            "Imported Model (1)", duplicate_id, 0);
    loading_duplicate.add_component<TransformComponent>();
    loading_duplicate.add_component<ModelComponent>(
        AssetHandle{"model:lifecycle"}, nullptr);
    loading_scene.queue_restored_model_runtime(duplicate_id);
    const uint64_t first_generation =
        loading_scene.model_runtime_generation(duplicate_id);
    passed &= require(
        first_generation != 0 &&
            loading_scene.remove_game_object_for_command(duplicate_id) &&
            loading_scene.take_pending_model_instances().empty() &&
            loading_scene.model_runtime_generation(duplicate_id) >
                first_generation,
        "Undo during Loading did not invalidate the duplicate request");

    GameObject& redone_duplicate =
        loading_scene.create_game_object_for_snapshot(
            "Imported Model (1)", duplicate_id, 0);
    redone_duplicate.add_component<TransformComponent>();
    redone_duplicate.add_component<ModelComponent>(
        AssetHandle{"model:lifecycle"}, nullptr);
    loading_scene.queue_restored_model_runtime(duplicate_id);
    const auto redone_pending = loading_scene.take_pending_model_instances();
    passed &= require(
        redone_pending.size() == 1 &&
            redone_pending.front().game_object_id == duplicate_id &&
            redone_pending.front().runtime_generation ==
                loading_scene.model_runtime_generation(duplicate_id) &&
            redone_pending.front().runtime_generation > first_generation,
        "Redo did not create a new valid runtime generation");

    // A result produced by the pre-Undo request must not mark the stable ID's
    // newer Redo incarnation missing.
    Scene::PendingModelInstance stale_result = redone_pending.front();
    stale_result.runtime_generation = first_generation;
    loading_scene.mark_model_missing(std::move(stale_result));
    passed &= require(
        loading_scene.missing_model_instances().empty() &&
            loading_scene.game_object(duplicate_id) != nullptr,
        "A stale load result overwrote the Redo incarnation");

    // Snapshot restoration keeps resource identity as UUIDs. Missing render
    // resources remain explicitly missing (with the material render fallback),
    // and a missing model never receives a fabricated runtime instance.
    Scene missing_scene;
    sentwin::scene::GameObjectSubtreeSnapshot missing_snapshot;
    missing_snapshot.root_id =
        GameObjectId::from_string("duplicate-missing-assets");
    missing_snapshot.root.id = missing_snapshot.root_id;
    missing_snapshot.root.name = "Missing Assets (1)";
    missing_snapshot.root.components.emplace_back(
        sentwin::scene::TransformSnapshot{});
    missing_snapshot.root.components.emplace_back(
        sentwin::scene::MeshRendererSnapshot{
        AssetHandle{"mesh:moved-or-missing"},
        AssetHandle{"material:moved-or-missing"}, Material{}});
    missing_snapshot.root.components.emplace_back(
        sentwin::scene::ModelSnapshot{AssetHandle{"model:moved-or-missing"}});
    const sentwin::scene::SnapshotResult missing_restore =
        sentwin::scene::restore_subtree(
        missing_scene, missing_snapshot, {}, 0);
    GameObject* missing_object =
        missing_scene.game_object(missing_snapshot.root_id);
    MeshRendererComponent* missing_renderer = missing_object
        ? missing_object->component<MeshRendererComponent>() : nullptr;
    ModelComponent* missing_model = missing_object
        ? missing_object->component<ModelComponent>() : nullptr;
    passed &= require(
        missing_restore.success && missing_renderer != nullptr &&
            missing_renderer->mesh().handle.uuid ==
                "mesh:moved-or-missing" &&
            missing_renderer->mesh().asset == nullptr &&
            missing_renderer->material_ref().handle.uuid ==
                "material:moved-or-missing" &&
            missing_renderer->material_ref().asset ==
                missing_scene.asset_manager().default_material_asset() &&
            missing_model != nullptr &&
            missing_model->model_ref().uuid ==
                "model:moved-or-missing" &&
            missing_model->runtime_instance() == nullptr,
        "Missing asset restore lost UUID identity or fabricated runtime data");

    auto missing_requests = missing_scene.take_pending_model_instances();
    passed &= require(missing_requests.size() == 1,
        "Missing Model restore did not use the asynchronous resolution path");
    if (!missing_requests.empty()) {
        missing_scene.mark_model_missing(std::move(missing_requests.front()));
    }
    passed &= require(
        missing_scene.missing_model_instances().size() == 1 &&
            missing_model->runtime_instance() == nullptr,
        "Missing Model state was not retained safely");

    // Project directory mutation must be immediate and independent of disk
    // rescans.
    const auto nonce =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("sentwin-model-delete-lifecycle-" + std::to_string(nonce));
    const std::filesystem::path models = root / "models";
    const std::filesystem::path source = models / "factory.fbx";
    std::filesystem::create_directories(models);
    std::ofstream(source).put('x');
    ProjectDirectoryCache directory_cache;
    directory_cache.set_root(root);
    passed &= require(
        wait_for_cache(directory_cache) &&
            contains(directory_cache, models, source),
        "Project directory cache did not contain the Model before deletion");
    directory_cache.remove(source);
    passed &= require(
        !contains(directory_cache, models, source),
        "Project directory cache did not remove the deleted Model immediately");

    // Both incremental registries must finish in a consistent deleted state.
    sentwin::assets::AssetRegistry asset_registry;
    sentwin::assets::AssetRegistryEntry source_entry;
    source_entry.handle.uuid = "source:lifecycle";
    source_entry.type = sentwin::assets::AssetType::Model;
    source_entry.relative_path = "models/factory.model";
    passed &= require(
        asset_registry.apply_created(source_entry) ==
            sentwin::assets::AssetRegistrationResult::Added &&
            asset_registry.apply_deleted(source_entry.handle.uuid) &&
            asset_registry.empty() &&
            asset_registry.validate_indices(),
        "AssetRegistry deletion left inconsistent UUID/path indices");

    sentwin::assets::PersistentArtifactRegistry artifacts;
    sentwin::assets::PersistentArtifactEntry model_artifact;
    model_artifact.uuid = "model:lifecycle";
    model_artifact.type = sentwin::assets::AssetType::Model;
    model_artifact.relative_path = "models/model-lifecycle.model";
    model_artifact.source_uuid = source_entry.handle.uuid;
    model_artifact.source_path = source_entry.relative_path;
    artifacts.upsert(model_artifact);
    sentwin::assets::ModelAssetDeletionResult delete_result;
    delete_result.source_uuid = source_entry.handle.uuid;
    delete_result.model_artifact_uuid = model_artifact.uuid;
    delete_result.deleted_artifact_uuids.push_back(model_artifact.uuid);
    passed &= require(
        artifacts.mark_source_deleting(source_entry.handle.uuid) &&
            artifacts.apply_delete_result(delete_result) &&
            artifacts.entries().empty() &&
            artifacts.source_state(source_entry.handle.uuid) ==
                sentwin::assets::ArtifactLifecycleState::Deleted,
        "PersistentArtifactRegistry did not commit the deleted lifecycle state");

    // A failed background delete must expose a terminal Failed result and
    // return to Idle only after the result is consumed.
    ModelDeleteJob delete_job;
    ModelDeleteJobRequest request;
    request.source_path = root / "models/missing.fbx";
    std::string start_error;
    passed &= require(
        delete_job.start(std::move(request), &start_error),
        "ModelDeleteJob did not accept a background delete request");
    const ModelDeleteJobState initial_state = delete_job.state();
    passed &= require(
        initial_state == ModelDeleteJobState::Queued ||
            initial_state == ModelDeleteJobState::Deleting ||
            initial_state == ModelDeleteJobState::Failed,
        "ModelDeleteJob exposed an invalid in-flight state");
    for (int attempt = 0;
         attempt < 500 && !delete_job.result_ready(); ++attempt)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    const auto failed_result = delete_job.take_result();
    passed &= require(
        failed_result.has_value() && !failed_result->success &&
            !failed_result->error.empty() &&
            delete_job.state() == ModelDeleteJobState::Idle,
        "Failed ModelDeleteJob did not publish its error and return to Idle");

    std::error_code filesystem_error;
    std::filesystem::remove_all(root, filesystem_error);
    Log::shutdown();
    return passed ? 0 : 1;
}
