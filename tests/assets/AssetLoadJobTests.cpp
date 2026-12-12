#include "../../src/assets/AssetLoadJob.h"
#include "../../src/assets/artifact/ModelArtifact.h"
#include "../../src/assets/artifact/ModelContainerArtifact.h"
#include "../../src/assets/MaterialAssetSerializer.h"
#include "../../src/core/ResourceCommitBudget.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <thread>

using namespace sentwin::assets;

namespace sentwin::assets {
thread_local std::function<void()> cpu_cache_before_decode_for_test;
}

namespace {

bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

std::optional<ModelAssetLoadResult> wait_result(AssetLoadJob& job) {
    for (int attempt = 0; attempt < 500 && !job.result_ready(); ++attempt)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    return job.take_result();
}

std::optional<MeshChunkLoadResult> wait_result(
    MeshChunkLoadJob& job) {
    for (int attempt = 0;
         attempt < 500 && !job.result_ready();
         ++attempt)
        std::this_thread::sleep_for(
            std::chrono::milliseconds(2));
    return job.take_result();
}

} // namespace

int main() {
    const auto root =
        std::filesystem::temp_directory_path() / "sentwin_asset_load_job";
    std::error_code filesystem_error;
    std::filesystem::remove_all(root, filesystem_error);
    std::filesystem::create_directories(root, filesystem_error);
    bool passed = true;
    std::string error;

    MeshAsset mesh;
    mesh.handle.uuid = "async-mesh";
    mesh.name = "Async Mesh";
    mesh.geometry.vertices.positions = {
        {0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    mesh.geometry.indices = {0, 1, 2};
    mesh.recalculate_bounds();
    mesh.submeshes = {{0, 3, 0, {}, mesh.bounds}};
    mesh.chunks = {{0, 3, 0, 3, {}, mesh.bounds}};

    ModelAsset model;
    model.handle.uuid = "async-model";
    model.name = "Async Model";
    model.root_node = 0;
    model.mesh_refs = {mesh.handle};
    ModelNode node;
    node.name = "Root";
    node.mesh_refs = {mesh.handle};
    node.local_bounds = mesh.bounds;
    node.hierarchy_bounds = mesh.bounds;
    model.nodes = {node};
    model.bounds = mesh.bounds;

    const auto model_path = root / "Model.model";
    const auto legacy_model_path = root / "LegacyModel.model";
    const auto mesh_path = root / "Mesh.mesh";
    passed &= require(
        ModelArtifactWriter::write(model, legacy_model_path, &error),
        "Could not write legacy Model test Artifact");
    passed &= require(
        ModelArtifactWriter::write(mesh, mesh_path, &error),
        "Could not write Mesh test Artifact");
    ModelContainerPackage model_container;
    std::vector<std::shared_ptr<MeshAsset>> container_meshes{
        std::make_shared<MeshAsset>(mesh)};
    passed &= require(pack_model_container(
        model, container_meshes, model_container, &error),
        "Could not pack Model Container test Artifact");
    passed &= require(ModelContainerIndexWriter::write(
        model_container, model_path, &error),
        "Could not write Model Container test Artifact");

    CpuAssetCache cache;
    // Stop the worker after lookup and before decode. The control operation
    // must finish while the worker is still parked, regardless of machine speed.
    {
        MeshAsset original = mesh;
        original.handle.uuid = "lifecycle-mesh";
        const auto path = root / "Lifecycle.mesh";
        for (int operation=0; operation<4; ++operation) {
            if (!require(ModelArtifactWriter::write(original, path, &error), error.c_str())) return 1;
            CpuAssetCache lifecycle_cache;
            std::promise<void> at_decode, resume_decode;
            auto ready = at_decode.get_future();
            auto resume = resume_decode.get_future();
            auto load = std::async(std::launch::async, [&] {
                cpu_cache_before_decode_for_test = [&] {
                    at_decode.set_value();
                    resume.wait();
                };
                std::string diagnostic;
                return lifecycle_cache.load_mesh(path, nullptr, nullptr, &diagnostic);
            });
            if (ready.wait_for(std::chrono::seconds(5)) != std::future_status::ready) {
                resume_decode.set_value();
                load.wait();
                std::cerr << "Mesh worker did not reach the decode boundary\n";
                return 1;
            }
            auto replacement = original;
            replacement.name = "Reimported Lifecycle";
            auto control = std::async(std::launch::async, [&] {
                if (lifecycle_cache.statistics().cache_misses != 1) return false;
                if (operation == 1) {
                    lifecycle_cache.clear();
                    return true;
                }
                if (operation == 2 && !ModelArtifactWriter::write(replacement, path, &error)) return false;
                if (operation == 3 && !std::filesystem::remove(path, filesystem_error)) return false;
                lifecycle_cache.invalidate(original.handle.uuid);
                return true;
            });
            const bool responsive = control.wait_for(std::chrono::seconds(5)) == std::future_status::ready;
            resume_decode.set_value();
            passed &= require(responsive, "Cache lock blocked the control operation at the decode boundary");
            passed &= require(control.get(), "Mesh lifecycle invalidation failed");
            passed &= require(!load.get() && lifecycle_cache.statistics().mesh_entries == 0,
                "Invalidate/clear/reimport/delete published an obsolete in-flight CPU asset");
            if (operation == 2) {
                auto held = lifecycle_cache.load_mesh(path, nullptr, nullptr, &error);
                passed &= require(held && held->name == replacement.name,
                    "Reimport failed to load the replacement asset after invalidation");
                lifecycle_cache.invalidate(original.handle.uuid);
                passed &= require(held && held->name == replacement.name && lifecycle_cache.statistics().mesh_entries == 0,
                    "Invalidation revoked or mutated a completed shared CPU asset");
            }
        }
    }
    ModelAssetLoadRequest request;
    request.model_uuid = model.handle.uuid;
    request.model_artifact_path = model_path;
    request.artifact_paths.emplace(mesh.handle.uuid, mesh_path);
    request.registry_generation = 7;

    CpuAssetCacheKey mesh_key;
    passed &= require(
        cache.artifact_key(
            mesh_path, AssetType::Mesh, mesh_key, &error),
        "Could not create Mesh Chunk Artifact identity");

    {
        using namespace sentwin::core;
        ResourceWorkLimits limits;limits.total=limits.cpu=limits.io=1;limits.outstanding[0]=1;
        auto gate=std::make_shared<ResourceWorkAdmission>(limits);
        ResourceWorkSpec occupied;occupied.kind=ResourceWorkKind::TextureDecode;
        auto blocker=gate->request(occupied);auto permit=blocker->try_start();
        AssetLoadJob controlled(gate);auto old=controlled.start_model(cache,request,&error);
        passed&=require(old&&old->state()==AssetLoadState::Queued&&gate->statistics().queued==1,
            "Model preparation started without shared admission");
        AssetLoadJob backpressured(gate);auto preserved=request;ResourceAdmissionError rejection;
        passed&=require(!backpressured.start_model_when_admitted(cache,preserved,&rejection,&error)&&
            rejection==ResourceAdmissionError::QueueCapacity&&preserved.model_uuid==request.model_uuid&&
            preserved.artifact_paths==request.artifact_paths&&!backpressured.result_ready()&&
            backpressured.ticket()->state()==AssetLoadState::Queued,"capacity wait consumed descriptor or created failed/running task");
        old->cancel();
        auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        while(!controlled.result_ready()&&std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
        auto cancelled=controlled.take_result();
        passed&=require(cancelled&&old->state()==AssetLoadState::Cancelled&&gate->statistics().category_outstanding[0]==0,
            "Queued Model cancellation did not wake/remove admission");
        auto fresh=controlled.start_model(cache,request,&error);old->cancel();
        passed&=require(fresh&&fresh!=old&&fresh->state()==AssetLoadState::Queued,"old ticket cancelled a new request");
        permit.finish();blocker.reset();deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        while(!controlled.result_ready()&&std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
        ResourceCommitBudget commit_budget;
        {CommitFrameBinding frame(commit_budget,1);commit_budget.finish(CommitLane::Preview,CommitReason::PreviewAccept,0,3);
            CommitStep commit(CommitLane::Model,CommitReason::ModelHandoff);
            passed&=require(!commit&&controlled.result_ready()&&fresh->state()==AssetLoadState::ReadyToCommit&&
                fresh->retained_payload_bytes()>0&&fresh->ready_nanoseconds()>0&&gate->statistics().reserved_working_bytes>0,
                "Budget-deferred model must retain AwaitingCommit and its immutable result lease");}
        {CommitFrameBinding frame(commit_budget,2);CommitStep commit(CommitLane::Model,CommitReason::ModelHandoff);
            passed&=require(bool(commit),"Old large model result starved by budget");}
        auto ready=controlled.take_result();
        passed&=require(ready&&ready->retained_payload_bytes==fresh->retained_payload_bytes(),"Worker result byte scalar was not preserved");
        passed&=require(ready&&ready->model&&fresh->state()==AssetLoadState::ReadyToCommit&&
            gate->statistics().running==0&&gate->statistics().reserved_working_bytes>0,"Model ready output lost reservation");
        controlled.mark_completed();
        passed&=require(gate->statistics().outstanding==0,"Model handoff retained admission after cache/publication ownership");
    }
    ModelAssetLoadRequest legacy_request = request;
    legacy_request.model_artifact_path = legacy_model_path;
    AssetLoadJob legacy_job;
    auto legacy_ticket = legacy_job.start_model(
        cache, legacy_request, &error);
    auto legacy_result = wait_result(legacy_job);
    passed &= require(legacy_ticket && legacy_result &&
        legacy_ticket->state() == AssetLoadState::Failed &&
        legacy_result->error.find("Reimport required") != std::string::npos,
        "Legacy Model Artifact did not explicitly require Reimport");

    AssetLoadJob successful_job;
    invalidate_artifact_file_cache(model_path);
    auto successful_ticket =
        successful_job.start_model(cache, request, &error);
    auto successful_result = wait_result(successful_job);
    passed &= require(
        successful_ticket && successful_result &&
        successful_ticket->state() == AssetLoadState::ReadyToCommit &&
        successful_result->model &&
        successful_result->meshes.size() == 1,
        "Asynchronous Asset load did not reach ReadyToCommit");
    passed &= require(successful_result && successful_result->queue_wait_milliseconds >= 0 &&
        successful_result->ready_at != std::chrono::steady_clock::time_point{} &&
        successful_result->statistics.model_deserialize_milliseconds >= 0 &&
        successful_result->statistics.mesh_deserialize_milliseconds >= 0 &&
        successful_result->statistics.file_open_count == 1 &&
        successful_result->statistics.read_call_count == 1 &&
        successful_result->statistics.read_bytes == std::filesystem::file_size(model_path) &&
        successful_result->statistics.copy_bytes > 0 &&
        successful_result->mesh_lookup.size() == successful_result->meshes.size() &&
        successful_result->vertex_count == mesh.geometry.vertices.positions.size() &&
        successful_result->statistics.cpu_load_total_milliseconds >= successful_result->statistics.deserialize_milliseconds(),
        "Queue/decode/read timing containment or ready timestamp is invalid");
    CpuAssetCacheKey current_key;
    passed &= require(
        cache.artifact_key(
            model_path, AssetType::Model, current_key, &error) &&
        validate_model_asset_load_commit(
            *successful_result,
            model.handle.uuid,
            7,
            true,
            &current_key,
            &error),
        "Valid asynchronous Asset result was rejected");
    successful_job.mark_completed();
    passed &= require(
        successful_ticket->state() == AssetLoadState::Completed,
        "Ready Asset result was not committed");

    ModelAssetLoadRequest invalid_request = request;
    invalid_request.model_artifact_path = root / "Missing.model";
    AssetLoadJob failed_job;
    auto failed_ticket =
        failed_job.start_model(cache, invalid_request, &error);
    auto failed_result = wait_result(failed_job);
    passed &= require(
        failed_ticket && failed_result &&
        failed_ticket->state() == AssetLoadState::Failed &&
        !failed_result->error.empty(),
        "Missing Artifact did not fail asynchronously");

    AssetLoadJob cancelled_job;
    auto cancelled_ticket =
        cancelled_job.start_model(cache, request, &error);
    cancelled_ticket->cancel();
    auto cancelled_result = wait_result(cancelled_job);
    passed &= require(
        cancelled_result &&
        cancelled_ticket->state() == AssetLoadState::Cancelled,
        "Cancelled Asset load did not enter Cancelled state");

    passed &= require(
        !validate_model_asset_load_commit(
            *successful_result,
            model.handle.uuid,
            7,
            false,
            nullptr,
            &error),
        "Deleted Asset result was accepted");
    passed &= require(
        !validate_model_asset_load_commit(
            *successful_result,
            model.handle.uuid,
            8,
            true,
            &current_key,
            &error),
        "Stale Registry generation was accepted");
    CpuAssetCacheKey changed_key = current_key;
    changed_key.content_hash = "changed";
    passed &= require(
        !validate_model_asset_load_commit(
            *successful_result,
            model.handle.uuid,
            7,
            true,
            &changed_key,
            &error),
        "Changed Artifact content was accepted");

    const auto corrupt_model_path = root / "CorruptModel.model";
    std::filesystem::copy_file(model_path, corrupt_model_path,
        std::filesystem::copy_options::overwrite_existing);
    {
        std::fstream corrupt(corrupt_model_path,
            std::ios::binary | std::ios::in | std::ios::out);
        corrupt.seekg(-1, std::ios::end);
        char value = 0;
        corrupt.read(&value, 1);
        value ^= 0x5a;
        corrupt.seekp(-1, std::ios::end);
        corrupt.write(&value, 1);
    }
    invalidate_artifact_file_cache(corrupt_model_path);
    ModelAssetLoadRequest corrupt_request = request;
    corrupt_request.model_artifact_path = corrupt_model_path;
    AssetLoadJob corrupt_job;
    auto corrupt_ticket = corrupt_job.start_model(
        cache, corrupt_request, &error);
    auto corrupt_result = wait_result(corrupt_job);
    passed &= require(corrupt_ticket && corrupt_result &&
        corrupt_ticket->state() == AssetLoadState::Failed &&
        corrupt_result->error.find("checksum") != std::string::npos,
        "Damaged Model Container was accepted by AssetLoadJob");

    ModelAsset updated_model = model;
    updated_model.name = "Async Model Reimported";
    ModelContainerPackage updated_container;
    passed &= require(pack_model_container(updated_model,
        container_meshes, updated_container, &error) &&
        ModelContainerIndexWriter::write(
            updated_container, model_path, &error),
        "Could not replace Model Container for Reimport validation");
    invalidate_artifact_file_cache(model_path);
    cache.invalidate(model.handle.uuid);
    CpuAssetCacheKey reimported_key;
    passed &= require(cache.artifact_key(model_path, AssetType::Model,
        reimported_key, &error) &&
        !validate_model_asset_load_commit(*successful_result,
            model.handle.uuid, 7, true, &reimported_key, &error),
        "Pre-Reimport AssetLoadJob result was accepted");

    std::filesystem::remove(model_path);
    invalidate_artifact_file_cache(model_path);
    CpuAssetCacheKey deleted_key;
    std::string deleted_key_error;
    passed &= require(!cache.artifact_key(model_path, AssetType::Model,
        deleted_key, &deleted_key_error) &&
        !validate_model_asset_load_commit(*successful_result,
            model.handle.uuid, 7, false, nullptr, &error),
        "Deleted Model Artifact remained committable");

    MeshChunkLoadRequest chunk_request;
    chunk_request.mesh_key = mesh_key;
    chunk_request.mesh_artifact_path = mesh_path;
    chunk_request.chunk_index = 0;
    chunk_request.registry_generation = 11;
    MeshChunkLoadJob chunk_job;
    auto chunk_ticket = chunk_job.start(chunk_request, &error);
    auto chunk_result = wait_result(chunk_job);
    passed &= require(
        chunk_ticket && chunk_result &&
        chunk_ticket->state() == AssetLoadState::ReadyToCommit &&
        chunk_result->payload.indices.size() == 3 &&
        chunk_result->payload.vertices.positions.size() == 3 &&
        chunk_result->payload_checksum_verified &&
        chunk_result->statistics.file_bytes_read <
            std::filesystem::file_size(mesh_path),
        "Asynchronous single Chunk load did not reach ReadyToCommit");
    passed &= require(
        validate_mesh_chunk_load_commit(
            *chunk_result,
            mesh.handle.uuid,
            0,
            11,
            true,
            &mesh_key,
            &error),
        "Valid asynchronous Chunk result was rejected");
    chunk_job.mark_completed();
    passed &= require(
        chunk_ticket->state() == AssetLoadState::Completed,
        "Ready Chunk result was not committed");

    MeshChunkLoadRequest missing_chunk_request = chunk_request;
    missing_chunk_request.mesh_artifact_path =
        root / "Missing.mesh";
    MeshChunkLoadJob missing_chunk_job;
    auto missing_chunk_ticket =
        missing_chunk_job.start(missing_chunk_request, &error);
    auto missing_chunk_result = wait_result(missing_chunk_job);
    passed &= require(
        missing_chunk_ticket && missing_chunk_result &&
        missing_chunk_ticket->state() == AssetLoadState::Failed &&
        !missing_chunk_result->error.empty(),
        "Deleted Mesh Artifact did not fail Chunk load");

    MeshChunkLoadJob cancelled_chunk_job;
    auto cancelled_chunk_ticket =
        cancelled_chunk_job.start(chunk_request, &error);
    cancelled_chunk_job.cancel();
    auto cancelled_chunk_result = wait_result(cancelled_chunk_job);
    passed &= require(
        cancelled_chunk_result &&
        cancelled_chunk_ticket->state() ==
            AssetLoadState::Cancelled,
        "Cancelled Chunk load did not enter Cancelled state");

    passed &= require(
        !validate_mesh_chunk_load_commit(
            *chunk_result,
            mesh.handle.uuid,
            0,
            12,
            true,
            &mesh_key,
            &error),
        "Stale Chunk Registry generation was accepted");
    passed &= require(
        !validate_mesh_chunk_load_commit(
            *chunk_result,
            mesh.handle.uuid,
            1,
            11,
            true,
            &mesh_key,
            &error),
        "Stale Chunk index was accepted");
    CpuAssetCacheKey stale_mesh_key = mesh_key;
    stale_mesh_key.content_hash = "reimported-content";
    passed &= require(
        !validate_mesh_chunk_load_commit(
            *chunk_result,
            mesh.handle.uuid,
            0,
            11,
            true,
            &stale_mesh_key,
            &error),
        "Reimported Chunk content hash was accepted");
    stale_mesh_key = mesh_key;
    ++stale_mesh_key.artifact_format_version;
    passed &= require(
        !validate_mesh_chunk_load_commit(
            *chunk_result,
            mesh.handle.uuid,
            0,
            11,
            true,
            &stale_mesh_key,
            &error),
        "Stale Chunk Artifact version was accepted");
    passed &= require(
        !validate_mesh_chunk_load_commit(
            *chunk_result,
            mesh.handle.uuid,
            0,
            11,
            false,
            nullptr,
            &error),
        "Deleted Chunk Asset result was accepted");

    ArtifactIdentity mesh_identity;
    passed &= require(
        read_artifact_identity(
            mesh_path, mesh_identity, &error),
        "Could not inspect Chunk test Artifact");
    const auto damaged_range_path = root / "DamagedRange.mesh";
    std::filesystem::copy_file(
        mesh_path, damaged_range_path,
        std::filesystem::copy_options::overwrite_existing,
        filesystem_error);
    {
        std::fstream file(
            damaged_range_path,
            std::ios::binary | std::ios::in | std::ios::out);
        const uint64_t chunk_payload_entry =
            mesh_identity.header.section_table_offset +
            (mesh_identity.header.section_count - 1) * 52;
        const uint64_t invalid_size = 1;
        file.seekp(static_cast<std::streamoff>(
            chunk_payload_entry + 16));
        file.write(
            reinterpret_cast<const char*>(&invalid_size),
            sizeof(invalid_size));
        file.seekp(static_cast<std::streamoff>(
            chunk_payload_entry + 24));
        file.write(
            reinterpret_cast<const char*>(&invalid_size),
            sizeof(invalid_size));
    }
    MeshChunkLoadRequest damaged_range_request = chunk_request;
    damaged_range_request.mesh_artifact_path = damaged_range_path;
    MeshChunkLoadJob damaged_range_job;
    auto damaged_range_ticket =
        damaged_range_job.start(damaged_range_request, &error);
    auto damaged_range_result = wait_result(damaged_range_job);
    passed &= require(
        damaged_range_ticket && damaged_range_result &&
        damaged_range_ticket->state() == AssetLoadState::Failed &&
        damaged_range_result->error.find("range") !=
            std::string::npos,
        "Damaged Chunk payload Range was accepted");

    const auto damaged_payload_path =
        root / "DamagedPayload.mesh";
    std::filesystem::copy_file(
        mesh_path, damaged_payload_path,
        std::filesystem::copy_options::overwrite_existing,
        filesystem_error);
    {
        std::fstream file(
            damaged_payload_path,
            std::ios::binary | std::ios::in | std::ios::out);
        const uint64_t chunk_payload_entry =
            mesh_identity.header.section_table_offset +
            (mesh_identity.header.section_count - 1) * 52;
        uint64_t chunk_payload_offset = 0;
        file.seekg(static_cast<std::streamoff>(
            chunk_payload_entry + 8));
        file.read(
            reinterpret_cast<char*>(&chunk_payload_offset),
            sizeof(chunk_payload_offset));
        const uint64_t damaged_byte_offset =
            chunk_payload_offset +
            chunk_result->payload.ranges.vertex.offset + 8;
        file.seekg(static_cast<std::streamoff>(
            damaged_byte_offset));
        char byte = 0;
        file.read(&byte, 1);
        byte ^= 1;
        file.seekp(static_cast<std::streamoff>(
            damaged_byte_offset));
        file.write(&byte, 1);
    }
    MeshChunkLoadRequest damaged_payload_request = chunk_request;
    damaged_payload_request.mesh_artifact_path =
        damaged_payload_path;
    MeshChunkLoadJob damaged_payload_job;
    auto damaged_payload_ticket =
        damaged_payload_job.start(
            damaged_payload_request, &error);
    auto damaged_payload_result =
        wait_result(damaged_payload_job);
    passed &= require(
        damaged_payload_ticket && damaged_payload_result &&
        damaged_payload_ticket->state() ==
            AssetLoadState::Failed &&
        damaged_payload_result->error.find("checksum") !=
            std::string::npos,
        "Damaged Chunk payload checksum was accepted");

    // Every async pipeline can carry the same value-only request identity.
    // Undo/Redo advances request_generation, while reimport advances
    // artifact_generation; either change must expire the old result.
    AsyncRequestIdentity completed_identity{
        "project-a", "scene-a", 7, 11, 3, "object-a", 4, 12,
        "model:test", 21, 9};
    passed &= require(validate_async_request_identity(
            completed_identity, completed_identity).success(),
        "Matching async request identity was rejected");
    AsyncRequestIdentity authoring_identity = completed_identity;
    authoring_identity.runtime_epoch = 0;
    authoring_identity.play_session_generation = 0;
    passed &= require(authoring_identity.valid() &&
            validate_async_request_identity(
                authoring_identity, authoring_identity).success(),
        "Edit-mode Model load identity was incorrectly rejected");
    AsyncRequestIdentity after_undo = completed_identity;
    ++after_undo.request_generation;
    const auto undo_expired = validate_async_request_identity(
        completed_identity, after_undo);
    passed &= require(!undo_expired.success() &&
            undo_expired.status ==
                AsyncRequestValidationStatus::AsyncResultExpired &&
            undo_expired.diagnostic.find("AsyncResultExpired") !=
                std::string::npos,
        "Undo/Redo request generation did not expire an old async result");
    AsyncRequestIdentity after_reimport = completed_identity;
    ++after_reimport.artifact_generation;
    passed &= require(!validate_async_request_identity(
            completed_identity, after_reimport).success(),
        "Reimport Artifact generation did not expire an old async result");
    AsyncRequestIdentity another_object = completed_identity;
    another_object.game_object_id = "object-b";
    passed &= require(!validate_async_request_identity(
            completed_identity, another_object).success(),
        "Async result crossed GameObject identity");
    AsyncRequestIdentity after_stop = completed_identity;
    ++after_stop.runtime_epoch;
    passed &= require(!validate_async_request_identity(
            completed_identity, after_stop).success(),
        "Stop RuntimeEpoch did not expire Runtime async work");
    AsyncRequestIdentity another_play = completed_identity;
    ++another_play.play_session_generation;
    passed &= require(!validate_async_request_identity(
            completed_identity, another_play).success(),
        "PlaySessionGeneration did not isolate Runtime async work");

    {
        sentwin::assets::MaterialAsset source;
        source.handle.uuid = "source-material-slot"; source.name = "Source red";
        source.base_color = {1, 0, 0, 1};
        const auto material_path = root / "Source.material";
        auto policy_model = model;
        policy_model.material_refs = {source.handle};
        policy_model.use_imported_materials = false;
        const auto policy_path = root / "Policy.model";
        const auto write_policy = [&] {
            auto mesh_copy = std::make_shared<MeshAsset>(mesh);
            ModelContainerPackage package;
            return pack_model_container(policy_model, std::span(&mesh_copy, 1), package, &error) &&
                ModelContainerIndexWriter::write(package, policy_path, &error);
        };
        passed &= require(ModelArtifactWriter::write(source, material_path, &error) &&
            write_policy(), error.c_str());
        ModelAssetLoadRequest policy_request;
        policy_request.model_uuid = policy_model.handle.uuid;
        policy_request.model_artifact_path = policy_path;
        policy_request.artifact_paths = {{mesh.handle.uuid, mesh_path}, {source.handle.uuid, material_path}};
        CpuAssetCache policy_cache;
        AssetLoadJob default_job;
        passed &= require(default_job.start_model(policy_cache, policy_request, &error) != nullptr, error.c_str());
        auto neutral = wait_result(default_job);
        if (neutral && !neutral->error.empty()) std::cerr << "Default policy load: " << neutral->error << '\n';
        passed &= require(neutral && neutral->error.empty() && neutral->materials.size() == 1 &&
            neutral->materials.front()->base_color.g == 1 && neutral->materials.front()->handle == source.handle,
            "Default display failed or replaced source slot identity");
        sentwin::assets::MaterialAsset disk_source;
        passed &= require(ModelArtifactReader::read(material_path, disk_source, &error) && disk_source.base_color.g == 0,
            "Default display modified the source material Artifact");
        policy_model.material_remaps[source.handle.uuid] = "custom-material-uuid";
        passed &= require(write_policy(), error.c_str());
        policy_cache.clear();
        sentwin::assets::MaterialAsset custom;
        custom.handle.uuid = "custom-material-uuid"; custom.name = "User blue";
        custom.base_color = {0, 0, 1, 1};
        ::MaterialAsset user;
        user.handle = custom.handle; user.name = custom.name;
        user.material.base_color = glm::vec3(custom.base_color);
        user.opacity=.45f;user.alpha_mode=AlphaMode::Mask;user.alpha_cutoff=.2f;user.double_sided=true;
        TextureAsset authored_texture;authored_texture.handle.uuid="authored-texture";authored_texture.name="Authored Texture";
        authored_texture.width=authored_texture.height=1;authored_texture.format=PixelFormat::Rgba8Srgb;
        authored_texture.color_space=ColorSpace::Srgb;authored_texture.mip_levels={{1,1,1,0,0,0,4}};
        authored_texture.data.assign(4,std::byte{255});
        const auto authored_texture_path=root/"Authored.texture";
        passed &= require(ModelArtifactWriter::write(authored_texture,authored_texture_path,&error),error.c_str());
        policy_request.artifact_paths[authored_texture.handle.uuid]=authored_texture_path;
        MaterialTextureBinding authored_binding;authored_binding.texture_ref=authored_texture.handle;
        authored_binding.texcoord_set=1;authored_binding.uv_transform[2][0]=.3f;user.textures.push_back(authored_binding);
        const auto user_path = root / "User.mat";
        passed &= require(MaterialAssetSerializer::save(user, user_path, &error), error.c_str());
        policy_request.user_material_paths.emplace(custom.handle.uuid, user_path);
        AssetLoadJob mapped_job;
        passed &= require(mapped_job.start_model(policy_cache, policy_request, &error) != nullptr, error.c_str());
        auto mapped = wait_result(mapped_job);
        passed &= require(mapped && mapped->source_materials.contains(source.handle.uuid) &&
            mapped->source_materials.at(source.handle.uuid).base_color==source.base_color,
            "Async material remap discarded read-only original source/slot guard");
        if (mapped && !mapped->error.empty()) std::cerr << "Mapped policy load: " << mapped->error << '\n';
        passed &= require(mapped && mapped->error.empty() && mapped->materials.size() == 1 &&
            mapped->materials.front()->base_color.b == 1 && mapped->materials.front()->base_color.r == 0 &&
            mapped->materials.front()->handle == source.handle,
            "UUID override did not take priority over default display or changed picking/draw slot identity");
        passed &= require(mapped && mapped->materials.size()==1 && mapped->textures.size()==1 &&
            mapped->materials.front()->base_color.a==.45f && mapped->materials.front()->alpha_mode==AlphaMode::Mask &&
            mapped->materials.front()->alpha_cutoff==.2f && mapped->materials.front()->double_sided &&
            !mapped->materials.front()->use_vertex_colors && mapped->materials.front()->textures==user.textures,
            "Authored v2 override lost texture/UV/alpha or its asynchronous dependency");
        policy_request.user_materials.clear();
        policy_request.user_material_paths.clear();
        policy_request.artifact_paths[custom.handle.uuid] = root / "MissingOverride.material";
        AssetLoadJob missing_override;
        passed &= require(missing_override.start_model(policy_cache, policy_request, &error) != nullptr, error.c_str());
        auto fallback = wait_result(missing_override);
        passed &= require(fallback && fallback->error.empty() && !fallback->warnings.empty() &&
            fallback->materials.front()->base_color==glm::vec4(1,0,1,1) &&
            fallback->model->material_remaps.at(source.handle.uuid) == custom.handle.uuid,
            "Missing override silently lost its UUID mapping");
        ModelContainerPackage policy_package;
        auto mesh_copy = std::make_shared<MeshAsset>(mesh);
        passed &= require(pack_model_container(policy_model, std::span(&mesh_copy, 1), policy_package, &error), error.c_str());
        auto legacy_package = policy_package;
        legacy_package.index.header.index_version = 1;
        legacy_package.index.use_imported_materials = true;
        legacy_package.index.material_remaps.clear();
        passed &= require(legacy_package.validate(&error), "Legacy index version was rejected");
        const auto container_policy_path = root / "PolicyContainer.model";
        ModelContainerPackage reopened;
        std::shared_ptr<ModelAsset> reopened_model;
        passed &= require(ModelContainerIndexWriter::write(policy_package, container_policy_path, &error) &&
            ModelContainerIndexReader::read(container_policy_path, reopened, &error) &&
            unpack_model_container_model(reopened, reopened_model, &error) && !reopened_model->use_imported_materials &&
            reopened_model->material_remaps == policy_model.material_remaps,
            "Container import display policy/UUID overrides did not survive reopen");
    }
    std::filesystem::remove_all(root, filesystem_error);
    return passed ? 0 : 1;
}
