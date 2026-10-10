#include "../../src/assets/artifact/ModelArtifact.h"
#include "../../src/assets/artifact/ModelContainerArtifact.h"
#include "../../src/assets/CpuAssetCache.h"
#include "../../src/assets/artifact/ArtifactHeader.h"
#include "../../src/assets/artifact/PersistentArtifactRegistry.h"
#include "../../src/assets/import/ModelSourceMeta.h"
#include "../../src/assets/model/MeshOptimizer.h"
#include "../../src/assets/import/ModelImportTransaction.h"
#include "../../src/assets/import/ModelAssetDeletionService.h"
#include "../../src/editor/ModelImportJob.h"
#include "../../src/editor/preview/ModelPreviewSource.h"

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
    texture.source_path = std::filesystem::path(
        u8"assets/models/\u8d34\u56fe/\u6f2b\u53cd\u5c04.png");
    texture.format=PixelFormat::Rgba8Srgb; texture.color_space=ColorSpace::Srgb;
    texture.width=texture.height=1; texture.mip_levels={{1,1,1,0,0,0,4}};
    texture.data={std::byte{255},std::byte{0},std::byte{0},std::byte{255}};
    for (MaterialTextureSemantic semantic : {
             MaterialTextureSemantic::BaseColor,
             MaterialTextureSemantic::Normal,
             MaterialTextureSemantic::MetallicRoughness,
             MaterialTextureSemantic::Occlusion,
             MaterialTextureSemantic::Emissive}) {
        MaterialTextureBinding texture_binding;
        texture_binding.semantic = semantic;
        texture_binding.texture_ref = texture.handle;
        material.textures.push_back(texture_binding);
    }
    material.textures[0].texcoord_set = 1;
    material.textures[0].uv_transform[0][0] = 2.0f;
    material.textures[0].uv_transform[1][1] = 0.5f;
    material.textures[0].uv_transform[2][0] = 0.125f;
    material.textures[0].uv_transform[2][1] = -0.25f;
    material.textures[1].uv_transform[2][0] = 0.75f;

    MeshAsset mesh; mesh.handle.uuid="mesh"; mesh.name="Triangle";
    mesh.geometry.vertices.positions={{0,0,0},{1,0,0},{0,1,0}};
    mesh.geometry.vertices.normals={{0,0,1},{0,0,1},{0,0,1}};
    mesh.geometry.vertices.tangents={{1,0,0,1},{1,0,0,1},{1,0,0,1}};
    mesh.geometry.vertices.texcoord0={{0,0},{1,0},{0,1}};
    mesh.geometry.vertices.texcoord1={{0.25f,0.25f},{0.75f,0.25f},{0.25f,0.75f}};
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

    ModelContainerIndex container_index;
    std::vector<std::shared_ptr<MeshAsset>> container_meshes{
        std::make_shared<MeshAsset>(mesh)};
    passed &= require(build_model_container_index(
        model, container_meshes, container_index, &error), error);
    passed &= require(
        container_index.header.node_count == 1 &&
        container_index.header.mesh_count == 1 &&
        container_index.header.chunk_count == mesh.chunks.size() &&
        container_index.nodes[0].mesh_indices == std::vector<uint32_t>{0},
        "Model Container index tables are incorrect");
    passed &= require(ModelContainerIndexWriter::write(
        container_index, root/"Container.model", &error), error);
    ModelContainerIndex container_roundtrip;
    passed &= require(ModelContainerIndexReader::read(
        root/"Container.model", container_roundtrip, &error), error);
    passed &= require(
        container_roundtrip.model_ref.uuid == model.handle.uuid &&
        container_roundtrip.nodes.size() == model.nodes.size() &&
        container_roundtrip.meshes.size() == 1 &&
        container_roundtrip.chunks.size() == mesh.chunks.size(),
        "Model Container index Roundtrip failed");
    ModelContainerPackage container_package;
    passed &= require(pack_model_container(
        model, container_meshes, container_package, &error), error);
    const auto& packed_mesh = container_package.index.meshes[0];
    passed &= require(
        packed_mesh.vertex_payload.size > 0 &&
        packed_mesh.index_payload.size ==
            mesh.geometry.indices.size() * sizeof(uint32_t) &&
        packed_mesh.lod_payload.size ==
            mesh.lod_indices.size() * sizeof(uint32_t) &&
        packed_mesh.meshlet_payload.size > 0 &&
        packed_mesh.vertex_payload.offset %
            kModelContainerPayloadAlignment == 0 &&
        packed_mesh.index_payload.offset %
            kModelContainerPayloadAlignment == 0 &&
        packed_mesh.lod_payload.offset %
            kModelContainerPayloadAlignment == 0 &&
        packed_mesh.meshlet_payload.offset %
            kModelContainerPayloadAlignment == 0 &&
        packed_mesh.vertex_payload.checksum != 0 &&
        packed_mesh.index_payload.checksum != 0 &&
        packed_mesh.meshlet_payload.checksum != 0,
        "Per-Mesh Model Container Payload ranges are incomplete");
    passed &= require(ModelContainerIndexWriter::write(
        container_package, root/"PackedContainer.model", &error), error);
    {
        auto lowest_mesh=std::make_shared<MeshAsset>(mesh);
        auto coarse=lowest_mesh->chunks[0].lods.back();coarse.level=uint32_t(lowest_mesh->chunks[0].lods.size());
        lowest_mesh->chunks[0].lods.push_back(coarse);
        ModelContainerPackage lowest_package;
        std::vector<std::shared_ptr<MeshAsset>> lowest_meshes{lowest_mesh};
        passed &= require(pack_model_container(model,lowest_meshes,lowest_package,&error),error);
        passed &= require(ModelContainerIndexWriter::write(lowest_package,root/"PreviewLowest.model",&error),error);
        auto lowest_source=nexus::editor::preview::create_model_preview_source({{"model",root/"PreviewLowest.model"}},{});
        auto lowest_index=lowest_source->read_index("model",error);
        if(lowest_index) {
            auto result=lowest_source->read_lowest_complete_lod(*lowest_index);
            passed &= require(result.payload && result.payload->draws[0].lod==coarse.level && coarse.level>0,"Lowest LOD selection regressed to LOD0");
        }else passed=false;
        auto source=nexus::editor::preview::create_model_preview_source({{"model",root/"PackedContainer.model"}},{});
        auto index=source->read_index("model",error);
        passed &= require(index.has_value(),"Bounded preview metadata failed: "+error);
        if(index) {
            auto preview=source->read_lowest_complete_lod(*index);
            passed &= require(preview.payload && preview.payload->complete_outline &&
                preview.payload->draws.size()==mesh.chunks.size(),"Lowest complete preview geometry failed: "+preview.diagnostic);
            if(preview.payload)for(const auto& draw:preview.payload->draws) {
                passed &= require(!draw.vertices.empty() && !draw.indices.empty() && draw.material_missing,
                    "Preview missing material fallback or geometry invalid");
                passed &= require(draw.lod==mesh.chunks[draw.chunk_index].lods.back().level,
                    "Preview selected higher precision LOD instead of lowest complete LOD");
            }
        }
        passed &= require(!source->read_index("deleted-model",error),"Deleted model UUID was accepted");
    }
    ModelContainerPackage packed_roundtrip;
    ModelContainerReadStatistics container_read_statistics;
    passed &= require(ModelContainerIndexReader::read(
        root/"PackedContainer.model", packed_roundtrip,
        &container_read_statistics, &error), error);
    passed &= require(
        packed_roundtrip.payload == container_package.payload &&
        packed_roundtrip.index.meshes[0].vertex_payload.offset ==
            packed_mesh.vertex_payload.offset &&
        packed_roundtrip.index.meshes[0].meshlet_payload.checksum ==
            packed_mesh.meshlet_payload.checksum,
        "Packed Model Container Payload Roundtrip failed");
    passed &= require(
        container_read_statistics.payload_range_request_count == 4 &&
        container_read_statistics.merged_payload_read_count == 1 &&
        container_read_statistics.file.file_open_count <= 1 &&
        container_read_statistics.payload_read_bytes <=
            packed_roundtrip.payload.size(),
        "Adjacent Model Container Payload ranges were not merged");
    ModelContainerPackage cached_checksum_roundtrip;
    ModelContainerReadStatistics cached_checksum_statistics;
    passed &= require(ModelContainerIndexReader::read(
        root/"PackedContainer.model", cached_checksum_roundtrip,
        &cached_checksum_statistics, &error), error);
    passed &= require(
        cached_checksum_statistics.checksum_cache_hit &&
        cached_checksum_roundtrip.checksums_verified,
        "Unmodified Model Container checksum validation was not cached");
    std::shared_ptr<ModelAsset> unpacked_model;
    std::vector<std::shared_ptr<MeshAsset>> unpacked_meshes;
    passed &= require(unpack_model_container_model(
        packed_roundtrip, unpacked_model, &error), error);
    passed &= require(unpack_model_container_meshes(
        packed_roundtrip, unpacked_meshes, &error), error);
    passed &= require(unpacked_model && unpacked_meshes.size() == 1 &&
        unpacked_model->mesh_refs == model.mesh_refs &&
        unpacked_model->nodes.size() == model.nodes.size() &&
        unpacked_meshes[0]->geometry.indices == mesh.geometry.indices &&
        unpacked_meshes[0]->chunks.size() == mesh.chunks.size() &&
        unpacked_meshes[0]->chunks[0].lods.size() ==
            mesh.chunks[0].lods.size(),
        "Model Container CPU Asset reconstruction failed");
    const auto damaged_container_path = root/"DamagedContainer.model";
    std::filesystem::copy_file(root/"PackedContainer.model",
        damaged_container_path,
        std::filesystem::copy_options::overwrite_existing);
    {
        std::fstream damaged(damaged_container_path,
            std::ios::binary | std::ios::in | std::ios::out);
        damaged.seekg(-1, std::ios::end);
        char byte = 0;
        damaged.read(&byte, 1);
        byte ^= 0x5a;
        damaged.seekp(-1, std::ios::end);
        damaged.write(&byte, 1);
    }
    invalidate_artifact_file_cache(damaged_container_path);
    ModelContainerPackage damaged_package;
    std::string damaged_package_error;
    passed &= require(!ModelContainerIndexReader::read(
        damaged_container_path, damaged_package, &damaged_package_error) &&
        damaged_package_error.find("checksum") != std::string::npos,
        "Damaged Model Container Payload checksum was accepted");
    ModelContainerIndex invalid_container = container_roundtrip;
    invalid_container.nodes[0].mesh_indices = {99};
    std::string invalid_container_error;
    passed &= require(!invalid_container.validate(
        std::filesystem::file_size(root/"Container.model"),
        &invalid_container_error),
        "Model Container accepted an out-of-range Mesh index");
    passed &= require(ModelArtifactWriter::write(model,root/"Model.model",&error),error);
    ModelContainerIndex legacy_container;
    std::string legacy_container_error;
    passed &= require(!ModelContainerIndexReader::read(
        root/"Model.model", legacy_container, &legacy_container_error) &&
        legacy_container_error.find("Reimport") != std::string::npos,
        "Legacy Model Artifact did not explicitly require Reimport");
    passed &= require(ModelArtifactWriter::write(mesh,root/"Mesh.mesh",&error),error);
    passed &= require(ModelArtifactWriter::write(material,root/"Material.material",&error),error);
    passed &= require(ModelArtifactWriter::write(texture,root/"Texture.texture",&error),error);

    CpuAssetCache cpu_cache;
    bool first_model_hit = true;
    bool second_model_hit = false;
    auto cached_model_a = cpu_cache.load_model(
        root/"Model.model", nullptr, &first_model_hit, &error);
    auto cached_model_b = cpu_cache.load_model(
        root/"Model.model", nullptr, &second_model_hit, &error);
    passed &= require(
        cached_model_a && cached_model_a == cached_model_b &&
        !first_model_hit && second_model_hit,
        "Multiple Model instances did not share the cached CPU ModelAsset");
    bool first_mesh_hit = true;
    bool second_mesh_hit = false;
    auto cached_mesh_a = cpu_cache.load_mesh(
        root/"Mesh.mesh", nullptr, &first_mesh_hit, &error);
    auto cached_mesh_b = cpu_cache.load_mesh(
        root/"Mesh.mesh", nullptr, &second_mesh_hit, &error);
    passed &= require(
        cached_mesh_a && cached_mesh_a == cached_mesh_b &&
        !first_mesh_hit && second_mesh_hit,
        "Multiple Model instances did not share the cached CPU MeshAsset");
    auto cache_statistics = cpu_cache.statistics();
    passed &= require(
        cache_statistics.cache_hits == 2 &&
        cache_statistics.cache_misses == 2 &&
        cache_statistics.load_count == 2 &&
        cache_statistics.resident_bytes > 0,
        "CPU Asset cache statistics are incorrect after cache hits");

    CpuAssetCache residency_cache;
    residency_cache.set_residency_budget(1, 2);
    residency_cache.set_current_frame(10);
    bool residency_hit = true;
    auto resident_mesh = residency_cache.load_mesh(
        root/"Mesh.mesh", nullptr, &residency_hit, &error);
    passed &= require(
        resident_mesh && !residency_hit &&
        residency_cache.collect_unused(11) == 0,
        "CPU Residency evicted a referenced or non-cooled Mesh");
    resident_mesh.reset();
    passed &= require(
        residency_cache.collect_unused(12) == 1 &&
        residency_cache.statistics().mesh_entries == 0,
        "CPU Residency did not evict an unused over-budget Mesh");
    residency_cache.set_current_frame(13);
    auto restored_mesh = residency_cache.load_mesh(
        root/"Mesh.mesh", nullptr, &residency_hit, &error);
    passed &= require(
        restored_mesh && !residency_hit &&
        residency_cache.statistics().reload_count == 1,
        "CPU Residency did not restore an evicted Mesh from Artifact");

    model.name = "Reimported Model";
    passed &= require(
        ModelArtifactWriter::write(model,root/"Model.model",&error), error);
    bool reimport_hit = true;
    auto reimported_model = cpu_cache.load_model(
        root/"Model.model", nullptr, &reimport_hit, &error);
    passed &= require(
        reimported_model && !reimport_hit &&
        reimported_model != cached_model_a &&
        reimported_model->name == "Reimported Model",
        "Reimport did not invalidate the cached Model Artifact identity");
    cpu_cache.invalidate(mesh.handle.uuid);
    bool invalidated_mesh_hit = true;
    auto invalidated_mesh = cpu_cache.load_mesh(
        root/"Mesh.mesh", nullptr, &invalidated_mesh_hit, &error);
    passed &= require(
        invalidated_mesh && !invalidated_mesh_hit &&
        invalidated_mesh != cached_mesh_a &&
        cpu_cache.statistics().eviction_count >= 2,
        "Explicit deletion/version invalidation did not evict CPU Assets");
    passed &= require(ModelArtifactVerifier::verify(
        root/"Model.model", AssetType::Model, &error), error);
    passed &= require(ModelArtifactVerifier::verify(
        root/"Mesh.mesh", AssetType::Mesh, &error), error);
    passed &= require(ModelArtifactVerifier::verify(
        root/"Material.material", AssetType::Material, &error), error);
    passed &= require(ModelArtifactVerifier::verify(
        root/"Texture.texture", AssetType::Texture, &error), error);
    TextureAsset unicode_texture_roundtrip;
    passed &= require(ModelArtifactReader::read(
        root/"Texture.texture", unicode_texture_roundtrip, &error), error);
    passed &= require(
        unicode_texture_roundtrip.source_path == texture.source_path,
        "Binary Texture Artifact did not preserve UTF-8 source paths");
    std::string wrong_type_error;
    passed &= require(
        !ModelArtifactVerifier::verify(
            root/"Mesh.mesh", AssetType::Texture, &wrong_type_error),
        "Artifact verifier accepted the wrong transaction asset type");
    ArtifactIdentity mesh_identity;
    ArtifactIdentity texture_identity;
    passed &= require(read_artifact_identity(
        root/"Mesh.mesh", mesh_identity, &error), error);
    passed &= require(read_artifact_identity(
        root/"Texture.texture", texture_identity, &error), error);
    passed &= require(
        mesh_identity.header.format_version ==
            kMeshArtifactFormatVersion &&
        mesh_identity.header.section_count >= 3 &&
        texture_identity.header.format_version ==
            kTextureArtifactFormatVersion &&
        texture_identity.header.section_count == 2,
        "Mesh or Texture was not written in binary section format");

    const auto legacy_mesh_path = root / "LegacyMesh.mesh";
    std::filesystem::copy_file(
        root / "Mesh.mesh",
        legacy_mesh_path,
        std::filesystem::copy_options::overwrite_existing,
        ec);
    {
        std::fstream legacy_file(
            legacy_mesh_path,
            std::ios::binary | std::ios::in | std::ios::out);
        const uint32_t legacy_version =
            kLegacyMeshArtifactFormatVersion;
        legacy_file.seekp(16);
        legacy_file.write(
            reinterpret_cast<const char*>(&legacy_version),
            sizeof(legacy_version));
    }
    MeshAsset legacy_mesh;
    std::string legacy_error;
    passed &= require(
        !ModelArtifactReader::read(
            legacy_mesh_path, legacy_mesh, &legacy_error) &&
        legacy_error.find("Reimport") != std::string::npos,
        "Legacy .mesh did not explicitly request Reimport");
    passed &= require(
        !ModelArtifactVerifier::verify(
            legacy_mesh_path, AssetType::Mesh, &legacy_error),
        "Legacy .mesh was accepted by the Artifact verifier");

    const auto previous_layout_mesh_path =
        root / "PreviousGpuLayoutMesh.mesh";
    std::filesystem::copy_file(
        root / "Mesh.mesh",
        previous_layout_mesh_path,
        std::filesystem::copy_options::overwrite_existing,
        ec);
    {
        std::fstream previous_layout_file(
            previous_layout_mesh_path,
            std::ios::binary | std::ios::in | std::ios::out);
        const uint32_t previous_layout_version =
            kMeshArtifactFormatVersion - 1;
        previous_layout_file.seekp(16);
        previous_layout_file.write(
            reinterpret_cast<const char*>(&previous_layout_version),
            sizeof(previous_layout_version));
    }
    MeshAsset previous_layout_mesh;
    std::string previous_layout_error;
    passed &= require(
        !ModelArtifactReader::read(
            previous_layout_mesh_path,
            previous_layout_mesh,
            &previous_layout_error) &&
        previous_layout_error.find("Reimport") != std::string::npos,
        "Previous GPU Vertex layout .mesh did not explicitly request Reimport");

    ModelAsset model2; MeshAsset mesh2; MaterialAsset material2; TextureAsset texture2;
    ArtifactLoadStatistics model_load_statistics;
    ArtifactLoadStatistics mesh_load_statistics;
    invalidate_artifact_file_cache(root/"Model.model");
    invalidate_artifact_file_cache(root/"Mesh.mesh");
    passed &= require(
        ModelArtifactReader::read(
            root/"Model.model",model2,&error,&model_load_statistics),
        error);
    passed &= require(
        ModelArtifactReader::read(
            root/"Mesh.mesh",mesh2,&error,&mesh_load_statistics),
        error);
    passed &= require(ModelArtifactReader::read(root/"Material.material",material2,&error),error);
    passed &= require(ModelArtifactReader::read(root/"Texture.texture",texture2,&error),error);
    passed &= require(model2.mesh_refs==model.mesh_refs && model2.nodes.size()==1,"Model references changed");
    passed &= require(mesh2.geometry.indices==mesh.geometry.indices,"Mesh indices changed");
    passed &= require(
        mesh2.gpu_layout_version == kGpuMeshArtifactLayoutVersion,
        "Mesh Artifact GPU layout metadata was not restored");
    passed &= require(
        model_load_statistics.file_bytes_read > 0 &&
        mesh_load_statistics.file_bytes_read > 0,
        "Artifact load statistics did not count file bytes");
    passed &= require(
        model_load_statistics.file_open_count == 1 &&
        model_load_statistics.read_call_count == 1 &&
        model_load_statistics.read_bytes ==
            std::filesystem::file_size(root/"Model.model") &&
        mesh_load_statistics.file_open_count == 1 &&
        mesh_load_statistics.read_call_count == 1 &&
        mesh_load_statistics.read_bytes ==
            std::filesystem::file_size(root/"Mesh.mesh"),
        "Cold Artifact load did not use one sequential file read");
    passed &= require(
        model_load_statistics.model_deserialize_milliseconds >= 0.0 &&
        mesh_load_statistics.mesh_deserialize_milliseconds >= 0.0 &&
        mesh_load_statistics.chunk_deserialize_milliseconds >= 0.0 &&
        mesh_load_statistics.lod_deserialize_milliseconds >= 0.0 &&
        mesh_load_statistics.meshlet_deserialize_milliseconds >= 0.0,
        "Artifact load statistics contain an invalid phase duration");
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
        mesh2.geometry.vertices.texcoord1 ==
            mesh.geometry.vertices.texcoord1 &&
        mesh2.geometry.vertices.colors0 ==
            mesh.geometry.vertices.colors0,
        "Binary Mesh vertex streams changed");
    MeshChunkArtifactPayload single_chunk;
    ArtifactLoadStatistics single_chunk_statistics;
    passed &= require(
        ModelArtifactReader::read_chunk(
            root/"Mesh.mesh", 0, single_chunk, &error,
            &single_chunk_statistics),
        error);
    passed &= require(
        single_chunk.chunk.index_count == 3 &&
        single_chunk.indices.size() == 3 &&
        single_chunk.vertices.positions.size() == 3 &&
        single_chunk.chunk.lods.size() == 1 &&
        single_chunk_statistics.file_bytes_read <
            std::filesystem::file_size(root/"Mesh.mesh"),
        "Single Chunk payload read did not restore isolated data");
    passed &= require(
        single_chunk_statistics.file_open_count == 0 &&
        single_chunk_statistics.read_call_count == 0 &&
        single_chunk_statistics.read_bytes == 0 &&
        single_chunk_statistics.file_cache_hit,
        "Unmodified Mesh Artifact did not reuse the shared file snapshot");
    passed &= require(
        material2.base_color == material.base_color &&
            material2.double_sided &&
            material2.textures.size() == material.textures.size() &&
            material2.texture(MaterialTextureSemantic::BaseColor) &&
            material2.texture(MaterialTextureSemantic::Normal) &&
            material2.texture(
                MaterialTextureSemantic::MetallicRoughness) &&
            material2.texture(MaterialTextureSemantic::Occlusion) &&
            material2.texture(MaterialTextureSemantic::Emissive) &&
            material2.textures[0].texcoord_set == 1 &&
            material2.textures[0].uv_transform ==
                material.textures[0].uv_transform &&
            material2.textures[1].uv_transform ==
                material.textures[1].uv_transform,
        "PBR Material bindings changed during Artifact Roundtrip");
    passed &= require(
        texture2.data == texture.data &&
            texture2.mip_levels.size() == 1 &&
            texture2.color_space == texture.color_space &&
            texture2.format == texture.format,
        "Texture data or color space changed");

    const auto corrupt_mesh = root/"Corrupt.mesh";
    std::filesystem::copy_file(root/"Mesh.mesh", corrupt_mesh);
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

    const auto checksum_mesh = root/"Checksum.mesh";
    std::filesystem::copy_file(root/"Mesh.mesh", checksum_mesh);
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
        large_mesh_optimization.lod_count >=
            large_mesh_optimization.chunk_count,
        "Large Mesh did not retain a safe LOD0 for every Chunk");
    passed &= require(ModelArtifactWriter::write(
        large_mesh, root/"Large.mesh", &error), error);
    const size_t random_chunk_index =
        large_mesh.chunks.size() / 2;
    MeshChunkArtifactPayload random_chunk;
    passed &= require(
        ModelArtifactReader::read_chunk(
            root/"Large.mesh", random_chunk_index,
            random_chunk, &error),
        error);
    passed &= require(
        random_chunk.chunk.index_count ==
            large_mesh.chunks[random_chunk_index].index_count &&
        !random_chunk.vertices.positions.empty() &&
        random_chunk.indices.size() ==
            large_mesh.chunks[random_chunk_index].index_count,
        "Random Chunk payload read returned the wrong Chunk");
    MeshChunkArtifactPayload invalid_chunk;
    std::string invalid_chunk_error;
    passed &= require(
        !ModelArtifactReader::read_chunk(
            root/"Large.mesh", large_mesh.chunks.size(),
            invalid_chunk, &invalid_chunk_error) &&
        invalid_chunk_error.find("out of range") != std::string::npos,
        "Chunk reader accepted an out-of-range Chunk");

    const auto invalid_range_path = root/"InvalidChunkRange.mesh";
    std::filesystem::copy_file(
        root/"Large.mesh", invalid_range_path,
        std::filesystem::copy_options::overwrite_existing, ec);
    ArtifactIdentity large_identity;
    passed &= require(
        read_artifact_identity(
            invalid_range_path, large_identity, &error),
        error);
    {
        std::fstream file(
            invalid_range_path,
            std::ios::binary | std::ios::in | std::ios::out);
        const uint64_t chunk_payload_entry =
            large_identity.header.section_table_offset +
            (large_identity.header.section_count - 1) * 52;
        const uint64_t invalid_section_size = 1;
        file.seekp(static_cast<std::streamoff>(
            chunk_payload_entry + 16));
        file.write(
            reinterpret_cast<const char*>(&invalid_section_size),
            sizeof(invalid_section_size));
        file.seekp(static_cast<std::streamoff>(
            chunk_payload_entry + 24));
        file.write(
            reinterpret_cast<const char*>(&invalid_section_size),
            sizeof(invalid_section_size));
    }
    invalid_chunk_error.clear();
    passed &= require(
        !ModelArtifactReader::read_chunk(
            invalid_range_path, 0,
            invalid_chunk, &invalid_chunk_error) &&
        invalid_chunk_error.find("range") != std::string::npos,
        "Chunk reader accepted an out-of-bounds payload Range");

    const auto damaged_chunk_path = root/"DamagedChunk.mesh";
    std::filesystem::copy_file(
        root/"Large.mesh", damaged_chunk_path,
        std::filesystem::copy_options::overwrite_existing, ec);
    {
        std::fstream file(
            damaged_chunk_path,
            std::ios::binary | std::ios::in | std::ios::out);
        file.seekg(-1, std::ios::end);
        char byte = 0;
        file.read(&byte, 1);
        byte ^= 0x1;
        file.seekp(-1, std::ios::end);
        file.write(&byte, 1);
    }
    MeshChunkArtifactPayload damaged_chunk;
    std::string damaged_chunk_error;
    passed &= require(
        !ModelArtifactReader::read_chunk(
            damaged_chunk_path,
            large_mesh.chunks.size() - 1,
            damaged_chunk, &damaged_chunk_error) &&
        damaged_chunk_error.find("checksum") != std::string::npos,
        "Chunk reader accepted a damaged payload");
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
        std::filesystem::file_size(root/"Large.mesh") <
            (raw_geometry_bytes + meshlet_payload_bytes) * 2 +
                32768,
        "Large Mesh Artifact is not using compact binary geometry Sections");

    ModelSourceMeta meta;
    meta.source_uuid = "source-model";
    meta.source_hash = "source-hash";
    meta.settings_hash = "settings-hash";
    meta.model_artifact_uuid = model.handle.uuid;
    meta.mesh_artifact_uuids = {mesh.handle.uuid};
    meta.material_artifact_uuids = {material.handle.uuid};
    meta.texture_artifact_uuids = {texture.handle.uuid};
    meta.source_path =
        root / std::filesystem::path(
            u8"\u6a21\u578b/\u6d4b\u8bd5.fbx");
    meta.dependencies.push_back({
        std::filesystem::path(
            u8"\u8d34\u56fe/\u6f2b\u53cd\u5c04.png"),
        "unicode-dependency-hash",
        ModelDependencyKind::Texture,
    });
    passed &= require(save_model_source_meta(
        meta, root/"Source.fbx.meta", &error), error);
    ModelSourceMeta loaded_meta;
    passed &= require(load_model_source_meta(
        root/"Source.fbx.meta", loaded_meta, &error), error);
    passed &= require(
        loaded_meta.source_uuid == meta.source_uuid &&
        loaded_meta.model_artifact_uuid == meta.model_artifact_uuid &&
        loaded_meta.source_path == meta.source_path &&
        loaded_meta.dependencies.size() == 1 &&
        loaded_meta.dependencies[0].path ==
            meta.dependencies[0].path,
        "Model .meta identity or Unicode path changed during round trip");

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
        root/"ArtifactRegistry.registry", &error), error);
    passed &= require(loaded_registry.entries().size() == registry.entries().size(),
        "Canonical Registry path did not read the existing legacy Registry");
    passed &= require(loaded_registry.save(root/"ArtifactRegistry.registry", &error), error);
    {
        std::ofstream corrupt(root/"ArtifactRegistry.registry", std::ios::trunc);
        corrupt << "{corrupt";
    }
    PersistentArtifactRegistry corrupt_registry;
    passed &= require(!corrupt_registry.load(root/"ArtifactRegistry.registry", &error),
        "A corrupt canonical Registry must not silently load the legacy copy");
    passed &= require(loaded_registry.save(root/"ArtifactRegistry.registry", &error), error);
    const PersistentArtifactEntry* model_entry =
        loaded_registry.find(model.handle.uuid);
    passed &= require(
        model_entry && model_entry->source_uuid == meta.source_uuid &&
        model_entry->source_path == meta.source_path &&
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

    PersistentArtifactRegistry lifecycle_registry = loaded_registry;
    ModelAssetDeletionResult lifecycle_delete;
    lifecycle_delete.source_uuid = meta.source_uuid;
    lifecycle_delete.model_artifact_uuid = model.handle.uuid;
    lifecycle_delete.deleted_artifact_uuids = {
        mesh.handle.uuid, material.handle.uuid, texture.handle.uuid};
    passed &= require(
        lifecycle_registry.mark_source_deleting(meta.source_uuid) &&
        lifecycle_registry.source_state(meta.source_uuid) ==
            ArtifactLifecycleState::Deleting &&
        lifecycle_registry.apply_delete_result(lifecycle_delete) &&
        lifecycle_registry.entries_for_source(meta.source_uuid).empty() &&
        lifecycle_registry.source_state(meta.source_uuid) ==
            ArtifactLifecycleState::Deleted,
        "Persistent incremental delete lifecycle did not reach Deleted");
    const auto lifecycle_registry_path =
        root / "LifecycleArtifactRegistry.nregistry";
    passed &= require(
        lifecycle_registry.save(lifecycle_registry_path, &error),
        "Deleted Source tombstone could not be saved");
    PersistentArtifactRegistry reloaded_lifecycle;
    passed &= require(
        reloaded_lifecycle.load(lifecycle_registry_path, &error) &&
        reloaded_lifecycle.source_state(meta.source_uuid) ==
            ArtifactLifecycleState::Deleted &&
        reloaded_lifecycle.entries_for_source(meta.source_uuid).empty(),
        "Deleted Source tombstone did not survive Registry reload");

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
    transaction_import.statistics.meshlet_count =
        static_cast<uint32_t>(
            mesh.chunks[0].lods[0].meshlets.size());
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
        transaction_result.artifact_count == 3 &&
        !std::filesystem::exists(
            transaction_root/"Library/Artifacts/meshes"/
            (mesh.handle.uuid + ".mesh")) &&
        std::filesystem::exists(model_meta_path(source_path)) &&
        std::filesystem::exists(
            transaction_root/"Library/ArtifactRegistry.nregistry"),
        "Model import transaction did not publish all control files");
    const std::string obsolete_texture_uuid =
        transaction_import.textures.front()->handle.uuid;
    const auto obsolete_texture_path =
        transaction_root/"Library/Artifacts/textures"/
        (obsolete_texture_uuid + ".texture");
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
            reimport.model->handle.uuid).size() == 1,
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
        deletion_result.deleted_artifact_uuids.size() == 2 &&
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
            (rollback_import.model->handle.uuid + ".model")),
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
    async_request.artifact_root = async_root / "Project/Library/Artifacts";
    async_request.artifact_registry_path =
        async_root / "Project/Library/ArtifactRegistry.nregistry";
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
