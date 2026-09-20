#include "../../src/assets/AssetLoadJob.h"
#include "../../src/assets/artifact/ModelArtifact.h"
#include "../../src/assets/artifact/ModelContainerArtifact.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

using namespace nexus::assets;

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
        std::filesystem::temp_directory_path() / "nexus_asset_load_job";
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
    auto successful_ticket =
        successful_job.start_model(cache, request, &error);
    auto successful_result = wait_result(successful_job);
    passed &= require(
        successful_ticket && successful_result &&
        successful_ticket->state() == AssetLoadState::ReadyToCommit &&
        successful_result->model &&
        successful_result->meshes.size() == 1,
        "Asynchronous Asset load did not reach ReadyToCommit");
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

    std::filesystem::remove_all(root, filesystem_error);
    return passed ? 0 : 1;
}
