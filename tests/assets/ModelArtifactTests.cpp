#include "../../src/assets/artifact/ModelArtifact.h"
#include "../../src/assets/artifact/ArtifactHeader.h"
#include "../../src/assets/artifact/PersistentArtifactRegistry.h"
#include "../../src/assets/import/ModelSourceMeta.h"
#include "../../src/assets/model/MeshOptimizer.h"
#include "../../src/assets/import/ModelImportTransaction.h"
#include "../../src/assets/import/ModelAssetDeletionService.h"
#include "../../src/editor/ModelImportJob.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

using namespace nexus::assets;

bool require(bool value, const std::string& message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

int main() {
    const auto root = std::filesystem::temp_directory_path() / "nexus_artifact_roundtrip";
    std::error_code ec; std::filesystem::remove_all(root, ec);
    std::string error; bool passed = true;

    MaterialAsset material; material.handle.uuid="mat"; material.name="Red";
    material.base_color={1,0,0,0.5f}; material.metallic=0.7f;
    material.alpha_mode=AlphaMode::Blend; material.double_sided=true;

    TextureAsset texture; texture.handle.uuid="tex"; texture.name="Pixel";
    texture.format=PixelFormat::Rgba8Srgb; texture.color_space=ColorSpace::Srgb;
    texture.width=texture.height=1; texture.mip_levels={{1,1,1,0,0,0,4}};
    texture.data={std::byte{255},std::byte{0},std::byte{0},std::byte{255}};
    MaterialTextureBinding texture_binding;
    texture_binding.texture_ref = texture.handle;
    material.textures.push_back(texture_binding);

    MeshAsset mesh; mesh.handle.uuid="mesh"; mesh.name="Triangle";
    mesh.geometry.vertices.positions={{0,0,0},{1,0,0},{0,1,0}};
    mesh.geometry.vertices.normals={{0,0,1},{0,0,1},{0,0,1}};
    mesh.geometry.vertices.tangents={{1,0,0,1},{1,0,0,1},{1,0,0,1}};
    mesh.geometry.vertices.texcoord0={{0,0},{1,0},{0,1}};
    mesh.geometry.vertices.colors0={{1,0,0,1},{0,1,0,1},{0,0,1,1}};
    mesh.geometry.indices={0,1,2}; mesh.recalculate_bounds();
    mesh.submeshes={{0,3,0,material.handle,mesh.bounds}};
    mesh.chunks={{0,3,0,3,material.handle,mesh.bounds}};
    mesh.lod_indices={0,1,2};
    mesh.chunks[0].lods.push_back({0,0,3,0.0f});
    MeshImportSettings meshlet_settings;
    meshlet_settings.max_triangles_per_chunk = 1;
    passed &= require(optimize_mesh_and_build_chunks(
        mesh, meshlet_settings, nullptr, &error), error);

    ModelAsset model; model.handle.uuid="model"; model.name="Model";
    model.root_node=0; model.mesh_refs={mesh.handle}; model.material_refs={material.handle};
    ModelNode node; node.name="Root"; node.mesh_refs={mesh.handle};
    node.local_bounds=mesh.bounds; node.hierarchy_bounds=mesh.bounds;
    model.nodes={node}; model.bounds=mesh.bounds;

    passed &= require(ModelArtifactWriter::write(model,root/"Model.nmodel",&error),error);
    passed &= require(ModelArtifactWriter::write(mesh,root/"Mesh.nmesh",&error),error);
    passed &= require(ModelArtifactWriter::write(material,root/"Material.nmaterial",&error),error);
    passed &= require(ModelArtifactWriter::write(texture,root/"Texture.ntexture",&error),error);
    passed &= require(ModelArtifactVerifier::verify(
        root/"Model.nmodel", AssetType::Model, &error), error);
    passed &= require(ModelArtifactVerifier::verify(
        root/"Mesh.nmesh", AssetType::Mesh, &error), error);
    passed &= require(ModelArtifactVerifier::verify(
        root/"Material.nmaterial", AssetType::Material, &error), error);
    passed &= require(ModelArtifactVerifier::verify(
        root/"Texture.ntexture", AssetType::Texture, &error), error);
    std::string wrong_type_error;
    passed &= require(
        !ModelArtifactVerifier::verify(
            root/"Mesh.nmesh", AssetType::Texture, &wrong_type_error),
        "Artifact verifier accepted the wrong transaction asset type");
    ArtifactIdentity mesh_identity;
    ArtifactIdentity texture_identity;
    passed &= require(read_artifact_identity(
        root/"Mesh.nmesh", mesh_identity, &error), error);
    passed &= require(read_artifact_identity(
        root/"Texture.ntexture", texture_identity, &error), error);
    passed &= require(
        mesh_identity.header.format_version ==
            kMeshArtifactFormatVersion &&
        mesh_identity.header.section_count >= 3 &&
        texture_identity.header.format_version ==
            kTextureArtifactFormatVersion &&
        texture_identity.header.section_count == 2,
        "Mesh or Texture was not written in binary section format");

    ModelAsset model2; MeshAsset mesh2; MaterialAsset material2; TextureAsset texture2;
    passed &= require(ModelArtifactReader::read(root/"Model.nmodel",model2,&error),error);
    passed &= require(ModelArtifactReader::read(root/"Mesh.nmesh",mesh2,&error),error);
    passed &= require(ModelArtifactReader::read(root/"Material.nmaterial",material2,&error),error);
    passed &= require(ModelArtifactReader::read(root/"Texture.ntexture",texture2,&error),error);
    passed &= require(model2.mesh_refs==model.mesh_refs && model2.nodes.size()==1,"Model references changed");
    passed &= require(mesh2.geometry.indices==mesh.geometry.indices,"Mesh indices changed");
    passed &= require(
        mesh2.chunks.size() == 1 &&
        mesh2.chunks[0].index_count == 3 &&
        mesh2.chunks[0].material_ref == material.handle &&
        mesh2.chunks[0].bounds.valid() &&
        mesh2.chunks[0].lods.size() == 1 &&
        mesh2.chunks[0].lods[0].meshlets.size() == 1 &&
        !mesh2.chunks[0].lods[0].meshlet_vertices.empty() &&
        mesh2.chunks[0].lods[0].meshlet_primitives.size() == 3 &&
        mesh2.lod_indices == mesh.lod_indices,
        "Mesh Chunk metadata changed");
    passed &= require(
        mesh2.geometry.vertices.positions ==
            mesh.geometry.vertices.positions &&
        mesh2.geometry.vertices.normals ==
            mesh.geometry.vertices.normals &&
        mesh2.geometry.vertices.tangents ==
            mesh.geometry.vertices.tangents &&
        mesh2.geometry.vertices.texcoord0 ==
            mesh.geometry.vertices.texcoord0 &&
        mesh2.geometry.vertices.colors0 ==
            mesh.geometry.vertices.colors0,
        "Binary Mesh vertex streams changed");
    passed &= require(material2.base_color==material.base_color && material2.double_sided,"Material changed");
    passed &= require(texture2.data==texture.data && texture2.mip_levels.size()==1,"Texture changed");

    const auto corrupt_mesh = root/"Corrupt.nmesh";
    std::filesystem::copy_file(root/"Mesh.nmesh", corrupt_mesh);
    {
        std::fstream file(
            corrupt_mesh, std::ios::binary | std::ios::in | std::ios::out);
        file.seekp(static_cast<std::streamoff>(
            mesh_identity.header.section_table_offset + 8));
        const uint64_t invalid_offset = 0;
        file.write(
            reinterpret_cast<const char*>(&invalid_offset),
            sizeof(invalid_offset));
    }
    MeshAsset corrupt_result;
    std::string corrupt_error;
    passed &= require(
        !ModelArtifactReader::read(
            corrupt_mesh, corrupt_result, &corrupt_error),
        "Binary Mesh reader accepted an invalid section range");

    const auto checksum_mesh = root/"Checksum.nmesh";
    std::filesystem::copy_file(root/"Mesh.nmesh", checksum_mesh);
    {
        std::fstream file(
            checksum_mesh, std::ios::binary | std::ios::in | std::ios::out);
        file.seekg(-1, std::ios::end);
        char byte = 0;
        file.read(&byte, 1);
        byte ^= 0x1;
        file.seekp(-1, std::ios::end);
        file.write(&byte, 1);
    }
    corrupt_error.clear();
    passed &= require(
        !ModelArtifactReader::read(
            checksum_mesh, corrupt_result, &corrupt_error) &&
        corrupt_error.find("checksum") != std::string::npos,
        "Binary Mesh reader accepted corrupted Section data");
    corrupt_error.clear();
    passed &= require(
        !ModelArtifactVerifier::verify(
            checksum_mesh, AssetType::Mesh, &corrupt_error) &&
        corrupt_error.find("checksum") != std::string::npos,
        "Lightweight verifier accepted corrupted Section data");

    MeshAsset large_mesh;
    large_mesh.handle.uuid = "large-mesh";
    large_mesh.name = "BinarySize";
    constexpr uint32_t large_vertex_count = 9999;
    large_mesh.geometry.vertices.positions.reserve(large_vertex_count);
    large_mesh.geometry.indices.reserve(large_vertex_count);
    for (uint32_t index = 0; index < large_vertex_count; ++index) {
        large_mesh.geometry.vertices.positions.push_back({
            static_cast<float>(index) * 0.1234567f,
            static_cast<float>(index % 97) * 0.2345678f,
            static_cast<float>(index % 53) * 0.3456789f});
        large_mesh.geometry.indices.push_back(index);
    }
    large_mesh.recalculate_bounds();
    large_mesh.submeshes.push_back({
        0, large_vertex_count, 0, {},
        large_mesh.bounds});
    MeshImportSettings large_mesh_settings;
    large_mesh_settings.max_triangles_per_chunk = 1024;
    large_mesh_settings.lod_target_error = 0.1f;
    MeshOptimizationStatistics large_mesh_optimization;
    passed &= require(optimize_mesh_and_build_chunks(
        large_mesh,
        large_mesh_settings,
        &large_mesh_optimization,
        &error), error);
    passed &= require(
        large_mesh_optimization.chunk_count >= 3 &&
        large_mesh_optimization.lod_count >
            large_mesh_optimization.chunk_count,
        "Large Mesh did not generate Chunk LOD metadata");
    passed &= require(ModelArtifactWriter::write(
        large_mesh, root/"Large.nmesh", &error), error);
    const uint64_t raw_geometry_bytes =
        large_vertex_count * (sizeof(glm::vec3) + sizeof(uint32_t)) +
            large_mesh.lod_indices.size() * sizeof(uint32_t);
    uint64_t meshlet_payload_bytes = 0;
    for (const MeshChunk& chunk : large_mesh.chunks) {
        for (const MeshChunk::Lod& lod : chunk.lods) {
            meshlet_payload_bytes +=
                lod.meshlet_vertices.size() * sizeof(uint32_t) +
                lod.meshlet_primitives.size() * sizeof(uint8_t) +
                lod.meshlets.size() * 64;
        }
    }
    passed &= require(
        std::filesystem::file_size(root/"Large.nmesh") <
            raw_geometry_bytes + meshlet_payload_bytes + 16384,
        "Large Mesh Artifact is not using compact binary geometry Sections");

    ModelSourceMeta meta;
    meta.source_uuid = "source-model";
    meta.source_hash = "source-hash";
    meta.settings_hash = "settings-hash";
    meta.model_artifact_uuid = model.handle.uuid;
    meta.mesh_artifact_uuids = {mesh.handle.uuid};
    meta.material_artifact_uuids = {material.handle.uuid};
    meta.texture_artifact_uuids = {texture.handle.uuid};
    passed &= require(save_model_source_meta(
        meta, root/"Source.fbx.meta", &error), error);
    ModelSourceMeta loaded_meta;
    passed &= require(load_model_source_meta(
        root/"Source.fbx.meta", loaded_meta, &error), error);
    passed &= require(
        loaded_meta.source_uuid == meta.source_uuid &&
        loaded_meta.model_artifact_uuid == meta.model_artifact_uuid,
        "Model .meta identity changed during round trip");

    ModelImportResult import_result;
    import_result.model = std::make_shared<ModelAsset>(model);
    import_result.meshes.push_back(std::make_shared<MeshAsset>(mesh));
    import_result.materials.push_back(std::make_shared<MaterialAsset>(material));
    import_result.textures.push_back(std::make_shared<TextureAsset>(texture));
    PersistentArtifactRegistry registry;
    registry.update_model_import(meta, import_result);
    passed &= require(registry.save(
        root/"ArtifactRegistry.nregistry", &error), error);
    PersistentArtifactRegistry loaded_registry;
    passed &= require(loaded_registry.load(
        root/"ArtifactRegistry.nregistry", &error), error);
    const PersistentArtifactEntry* model_entry =
        loaded_registry.find(model.handle.uuid);
    passed &= require(
        model_entry && model_entry->source_uuid == meta.source_uuid &&
        model_entry->dependencies.size() == 2 &&
        loaded_registry.entries_for_source(meta.source_uuid).size() == 4,
        "Persistent Artifact Registry lost ownership or dependencies");
    passed &= require(
        loaded_registry.find(mesh.handle.uuid)->format_version ==
            kMeshArtifactFormatVersion &&
        loaded_registry.find(texture.handle.uuid)->format_version ==
            kTextureArtifactFormatVersion,
        "Persistent Artifact Registry lost binary format versions");
    passed &= require(
        loaded_registry.dependencies(model.handle.uuid).size() == 2 &&
        loaded_registry.dependents(material.handle.uuid).size() == 2 &&
        loaded_registry.transitive_dependencies(model.handle.uuid).size() == 3,
        "Artifact dependency graph query failed");

    const auto transaction_root = root / "transaction";
    std::filesystem::create_directories(transaction_root / "assets/models");
    const auto source_path = transaction_root / "assets/models/Source.obj";
    std::ofstream(source_path) << "model source";
    ModelImportResult transaction_import;
    transaction_import.success = true;
    transaction_import.source_format = ModelSourceFormat::Obj;
    transaction_import.source_path = source_path;
    transaction_import.model = std::make_shared<ModelAsset>(model);
    transaction_import.meshes = {std::make_shared<MeshAsset>(mesh)};
    transaction_import.materials = {std::make_shared<MaterialAsset>(material)};
    transaction_import.textures = {std::make_shared<TextureAsset>(texture)};
    transaction_import.statistics.source_file_bytes =
        std::filesystem::file_size(source_path);
    transaction_import.statistics.node_count = 1;
    transaction_import.statistics.mesh_count = 1;
    transaction_import.statistics.submesh_count = 1;
    transaction_import.statistics.chunk_count = 1;
    transaction_import.statistics.lod_count = 1;
    transaction_import.statistics.vertex_count = 3;
    transaction_import.statistics.index_count = 3;
    transaction_import.statistics.material_count = 1;
    transaction_import.statistics.texture_count = 1;
    ModelImportTransaction transaction;
    ModelImportCommitResult transaction_result;
    passed &= require(transaction.commit(
        source_path, MeshImportSettings{}, transaction_import,
        transaction_result, &error,
        transaction_root/"Library/Artifacts",
        transaction_root/"Library/ArtifactRegistry.nregistry"), error);
    passed &= require(
        transaction_result.artifact_count == 4 &&
        std::filesystem::exists(model_meta_path(source_path)) &&
        std::filesystem::exists(
            transaction_root/"Library/ArtifactRegistry.nregistry"),
        "Model import transaction did not publish all control files");
    const std::string obsolete_texture_uuid =
        transaction_import.textures.front()->handle.uuid;
    const auto obsolete_texture_path =
        transaction_root/"Library/Artifacts/textures"/
        (obsolete_texture_uuid + ".ntexture");
    ModelImportResult reimport = transaction_import;
    reimport.model =
        std::make_shared<ModelAsset>(*transaction_import.model);
    reimport.meshes = {
        std::make_shared<MeshAsset>(*transaction_import.meshes.front())};
    reimport.materials = {
        std::make_shared<MaterialAsset>(
            *transaction_import.materials.front())};
    reimport.materials.front()->textures.clear();
    reimport.textures.clear();
    reimport.statistics.texture_count = 0;
    ModelImportCommitResult reimport_result;
    const bool reimport_committed = transaction.commit(
        source_path, MeshImportSettings{}, reimport,
        reimport_result, &error,
        transaction_root/"Library/Artifacts",
        transaction_root/"Library/ArtifactRegistry.nregistry");
    passed &= require(reimport_committed, "Reimport failed: " + error);
    passed &= require(
        !std::filesystem::exists(obsolete_texture_path),
        "Reimport did not remove an obsolete unreferenced Artifact");

    const auto temporarily_missing_source =
        source_path.string() + ".external-delete";
    std::filesystem::rename(source_path, temporarily_missing_source);
    PersistentArtifactRegistry reconciled;
    error.clear();
    const bool registry_reloaded = reconciled.load(
        transaction_root/"Library/ArtifactRegistry.nregistry", &error);
    passed &= require(registry_reloaded, "Registry reload failed: " + error);
    error.clear();
    const bool registry_repaired = reconciled.repair_from_disk(
        transaction_root/"assets",
        transaction_root/"Library/Artifacts", &error);
    passed &= require(registry_repaired, "Registry repair failed: " + error);
    const auto* source_missing_entry =
        reconciled.find(reimport.model->handle.uuid);
    passed &= require(
        source_missing_entry &&
        source_missing_entry->state ==
            ArtifactLifecycleState::SourceMissing,
        "External source deletion was not detected as SourceMissing; state=" +
        (source_missing_entry
            ? std::to_string(static_cast<int>(source_missing_entry->state))
            : std::string("missing-entry")));
    std::filesystem::rename(temporarily_missing_source, source_path);

    std::filesystem::remove(
        transaction_root/"Library/ArtifactRegistry.nregistry");
    PersistentArtifactRegistry rebuilt;
    passed &= require(rebuilt.repair_from_disk(
        transaction_root/"assets",
        transaction_root/"Library/Artifacts", &error), error);
    passed &= require(
        rebuilt.find(reimport.model->handle.uuid) &&
        rebuilt.transitive_dependencies(
            reimport.model->handle.uuid).size() == 2,
        "Registry rebuild did not recover Artifact ownership/dependencies");
    passed &= require(rebuilt.save(
        transaction_root/"Library/ArtifactRegistry.nregistry", &error), error);

    ModelAssetDeletionService deletion_service;
    ModelAssetDeletionResult deletion_result;
    passed &= require(deletion_service.remove(
        source_path, deletion_result, &error,
        transaction_root/"Library/Artifacts",
        transaction_root/"Library/ArtifactRegistry.nregistry"), error);
    PersistentArtifactRegistry deleted_registry;
    passed &= require(deleted_registry.load(
        transaction_root/"Library/ArtifactRegistry.nregistry", &error), error);
    passed &= require(
        !std::filesystem::exists(source_path) &&
        !std::filesystem::exists(model_meta_path(source_path)) &&
        deletion_result.deleted_artifact_uuids.size() == 3 &&
        deleted_registry.entries().empty(),
        "Model Asset deletion did not remove source, metadata, Artifacts, "
        "and Registry entries");

    const auto rollback_root = root / "rollback";
    std::filesystem::create_directories(rollback_root / "assets/models");
    const auto rollback_source =
        rollback_root / "assets/models/Rollback.obj";
    std::ofstream(rollback_source) << "rollback source";
    std::filesystem::create_directories(rollback_root / "Library");
    std::ofstream(rollback_root / "Library/ArtifactRegistry.nregistry")
        << "{ invalid registry";
    ModelImportResult rollback_import = transaction_import;
    rollback_import.source_path = rollback_source;
    rollback_import.model =
        std::make_shared<ModelAsset>(*transaction_import.model);
    rollback_import.meshes = {
        std::make_shared<MeshAsset>(*transaction_import.meshes.front())};
    rollback_import.materials = {
        std::make_shared<MaterialAsset>(
            *transaction_import.materials.front())};
    rollback_import.textures = {
        std::make_shared<TextureAsset>(
            *transaction_import.textures.front())};
    rollback_import.statistics.source_file_bytes =
        std::filesystem::file_size(rollback_source);
    ModelImportCommitResult rollback_result;
    std::string expected_error;
    passed &= require(!transaction.commit(
        rollback_source, MeshImportSettings{}, rollback_import,
        rollback_result, &expected_error,
        rollback_root/"Library/Artifacts",
        rollback_root/"Library/ArtifactRegistry.nregistry"),
        "Transaction unexpectedly accepted an invalid Registry");
    passed &= require(
        !std::filesystem::exists(model_meta_path(rollback_source)) &&
        !std::filesystem::exists(
            rollback_root/"Library/Artifacts/models"/
            (rollback_import.model->handle.uuid + ".nmodel")),
        "Failed import transaction left published files behind");

    const auto async_root = root / "async";
    const auto async_asset_root = async_root / "Project/assets";
    const auto async_source =
        async_asset_root / "models/Async.obj";
    const auto async_material =
        async_source.parent_path() / "Async.mtl";
    std::filesystem::create_directories(async_source.parent_path());
    std::ofstream(async_source)
        << "o Async\n"
        << "mtllib Async.mtl\n"
        << "usemtl Surface\n"
        << "v 0 0 0\n"
        << "v 1 0 0\n"
        << "v 0 1 0\n"
        << "f 1 2 3\n";
    std::ofstream(async_material)
        << "newmtl Surface\n"
        << "Kd 1 0 0\n";
    ModelImportJob import_job;
    ModelImportRequest async_request;
    async_request.source_path = async_source;
    async_request.asset_root = async_asset_root;
    passed &= require(import_job.start(async_request, &error), error);
    std::string duplicate_error;
    passed &= require(
        !import_job.start(async_request, &duplicate_error),
        "Background importer accepted a duplicate concurrent job");
    const auto async_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!import_job.result_ready() &&
           std::chrono::steady_clock::now() < async_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    std::optional<ModelImportJobResult> async_result =
        import_job.take_result();
    passed &= require(
        async_result && async_result->success &&
        std::filesystem::exists(async_source) &&
        std::filesystem::exists(
            async_root / "Project/Library/ArtifactRegistry.nregistry"),
        "Background Model import did not complete in the project paths");

    ModelImportJob unchanged_job;
    passed &= require(
        unchanged_job.start(async_request, &error), error);
    const auto unchanged_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!unchanged_job.result_ready() &&
           std::chrono::steady_clock::now() < unchanged_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    std::optional<ModelImportJobResult> unchanged_result =
        unchanged_job.take_result();
    passed &= require(
        unchanged_result && unchanged_result->success &&
        unchanged_result->skipped_unchanged &&
        unchanged_result->commit.artifact_count == 0,
        "Unchanged Reimport did not skip Assimp and Artifact generation");

    std::ofstream(async_material, std::ios::trunc)
        << "newmtl Surface\n"
        << "Kd 0 1 0\n";
    ModelImportJob dependency_job;
    passed &= require(
        dependency_job.start(async_request, &error), error);
    const auto dependency_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!dependency_job.result_ready() &&
           std::chrono::steady_clock::now() < dependency_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    std::optional<ModelImportJobResult> dependency_result =
        dependency_job.take_result();
    passed &= require(
        dependency_result && dependency_result->success &&
        dependency_result->dependencies_only &&
        dependency_result->commit.artifact_count ==
            dependency_result->import.import_result.materials.size() +
            dependency_result->import.import_result.textures.size(),
        "Material dependency change rebuilt Model or Mesh Artifacts");

    std::filesystem::remove_all(root,ec);
    return passed ? 0 : 1;
}
