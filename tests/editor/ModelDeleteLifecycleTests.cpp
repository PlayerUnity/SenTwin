#include "../../src/assets/artifact/PersistentArtifactRegistry.h"
#include "../../src/assets/registry/AssetRegistry.h"
#include "../../src/editor/ModelDeleteJob.h"
#include "../../src/editor/ProjectDirectoryCache.h"
#include "../../src/core/Log.h"
#include "../../src/scene/ChunkDemandSet.h"
#include "../../src/scene/ModelRuntimeResourceReferences.h"
#include "../../src/scene/Scene.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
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
    auto model = std::make_shared<nexus::assets::ModelAsset>();
    model->handle.uuid = "model:lifecycle";
    model->name = "Lifecycle Model";
    model->root_node = 0;
    model->bounds = Aabb(glm::vec3(-1.0f), glm::vec3(1.0f));
    nexus::assets::ModelNode root;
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
        "NexusModelDeleteLifecycleTestLogs");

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

    // Project directory mutation must be immediate and independent of disk
    // rescans.
    const auto nonce =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("nexus-model-delete-lifecycle-" + std::to_string(nonce));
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
    nexus::assets::AssetRegistry asset_registry;
    nexus::assets::AssetRegistryEntry source_entry;
    source_entry.handle.uuid = "source:lifecycle";
    source_entry.type = nexus::assets::AssetType::Model;
    source_entry.relative_path = "models/factory.nmodel";
    passed &= require(
        asset_registry.apply_created(source_entry) ==
            nexus::assets::AssetRegistrationResult::Added &&
            asset_registry.apply_deleted(source_entry.handle.uuid) &&
            asset_registry.empty() &&
            asset_registry.validate_indices(),
        "AssetRegistry deletion left inconsistent UUID/path indices");

    nexus::assets::PersistentArtifactRegistry artifacts;
    nexus::assets::PersistentArtifactEntry model_artifact;
    model_artifact.uuid = "model:lifecycle";
    model_artifact.type = nexus::assets::AssetType::Model;
    model_artifact.relative_path = "models/model-lifecycle.nmodel";
    model_artifact.source_uuid = source_entry.handle.uuid;
    model_artifact.source_path = source_entry.relative_path;
    artifacts.upsert(model_artifact);
    nexus::assets::ModelAssetDeletionResult delete_result;
    delete_result.source_uuid = source_entry.handle.uuid;
    delete_result.model_artifact_uuid = model_artifact.uuid;
    delete_result.deleted_artifact_uuids.push_back(model_artifact.uuid);
    passed &= require(
        artifacts.mark_source_deleting(source_entry.handle.uuid) &&
            artifacts.apply_delete_result(delete_result) &&
            artifacts.entries().empty() &&
            artifacts.source_state(source_entry.handle.uuid) ==
                nexus::assets::ArtifactLifecycleState::Deleted,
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
