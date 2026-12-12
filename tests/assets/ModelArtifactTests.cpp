#include "../../src/assets/artifact/ModelArtifact.h"
#include "../../src/assets/artifact/ModelContainerArtifact.h"
#include "../../src/assets/CpuAssetCache.h"
#include "../../src/assets/artifact/ArtifactHeader.h"
#include "../../src/assets/artifact/PersistentArtifactRegistry.h"
#include "../../src/assets/import/ModelSourceMeta.h"
#include "../../src/assets/model/MeshOptimizer.h"
#include "../../src/assets/import/ModelImportTransaction.h"
#include "../../src/assets/import/AssimpMeshImporter.h"
#include "../../src/assets/import/ModelImportService.h"
#include "../../src/assets/import/ModelAssetDeletionService.h"
#include "../../src/editor/ModelImportJob.h"
#include "../../src/editor/ProjectFileOperations.h"
#include "../../src/editor/preview/ModelPreviewSource.h"
#include "../../src/core/Utf8Path.h"

#include <chrono>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>
#include <future>

using namespace sentwin::assets;

bool require(bool value, const std::string& message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

bool material_project_move_test();
int model_prefab_import_tests();
int model_skin_import_tests();
int model_animation_import_tests();
int prepare_model_prefab_placement_fixture(const std::filesystem::path&);
int prepare_model_prefab_reimport_fixture(const std::filesystem::path&);

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "--model-prefab-import") == 0)
        return model_prefab_import_tests();
    if (argc == 2 && std::strcmp(argv[1], "--model-skin-import") == 0)
        return model_skin_import_tests();
    if (argc == 2 && std::strcmp(argv[1], "--model-animation-import") == 0)
        return model_animation_import_tests();
    if (argc == 3 && std::strcmp(argv[1], "--prepare-model-prefab-placement") == 0)
        return prepare_model_prefab_placement_fixture(std::filesystem::u8path(argv[2]));
    if (argc == 3 && std::strcmp(argv[1], "--prepare-model-prefab-reimport") == 0)
        return prepare_model_prefab_reimport_fixture(std::filesystem::u8path(argv[2]));
    if (argc == 4 && std::strcmp(argv[1], "--reimport-project") == 0) {
        const auto fixture = std::filesystem::absolute(std::filesystem::u8path(argv[2])).lexically_normal();
        const auto workspace_build = std::filesystem::absolute("build");
        const auto relative = fixture.lexically_relative(workspace_build);
        if (relative.empty() || relative.is_absolute() || *relative.begin() == "..") {
            std::cerr << "Acceptance imports are restricted to workspace build fixtures"; return 1;
        }
        ModelImportRequest request;
        request.asset_root = fixture / "Assets";
        request.source_path = request.asset_root / std::filesystem::u8path(argv[3]);
        request.artifact_root = fixture / "Library/Artifacts";
        request.artifact_registry_path = fixture / "Library/ArtifactRegistry.registry";
        if (!model_source_is_in_assets(request.asset_root, request.source_path)) return 1;
        ModelImportJob job; std::string error;
        const auto begin = std::chrono::steady_clock::now();
        if (!job.start(request, &error)) { std::cerr << error; return 1; }
        while (!job.result_ready()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        auto result = job.take_result();
        if (!result || !result->success) { std::cerr << (result ? result->error : "No result"); return 1; }
        std::cout << "ACCEPTANCE_REIMPORT Ms=" << std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count()
            << " Skipped=" << result->skipped_unchanged << " Artifacts=" << result->commit.artifact_count << '\n';
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[1], "--measure-reimport") == 0) {
        const auto root = std::filesystem::temp_directory_path() /
            ("import-cache-measurement-" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        ModelImportRequest request;
        request.source_path = std::filesystem::u8path(argv[2]);
        request.asset_root = root / "Assets";
        request.artifact_root = root / "Library/Artifacts";
        request.artifact_registry_path = root / "Library/ArtifactRegistry.registry";
        std::string error;
        for (int run = 0; run < 2; ++run) {
            ModelImportJob job;
            const auto begin = std::chrono::steady_clock::now();
            if (!job.start(request, &error)) { std::cerr << error; return 1; }
            while (!job.result_ready()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
            auto result = job.take_result();
            if (!result || !result->success || (run == 1 && !result->skipped_unchanged)) {
                std::cerr << "Reimport measurement failed: " << (result ? result->error : error); return 1;
            }
            std::cout << "REIMPORT_TIMING Run=" << run << " Ms=" <<
                std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count()
                << " Skipped=" << result->skipped_unchanged << " Artifacts=" << result->commit.artifact_count
                << " ServiceMs=" << result->import_service_milliseconds
                << " VerifyMs=" << result->commit.verify_milliseconds << std::endl;
            request.source_path = result->import.project_source_path;
        }
        std::error_code cleanup;
        std::filesystem::remove_all(root, cleanup);
        return 0;
    }
    if (argc == 3 && (std::strcmp(argv[1], "--measure-container") == 0 ||
            std::strcmp(argv[1], "--measure-container-hot") == 0)) {
        const auto path = std::filesystem::u8path(argv[2]);
        const bool hot = std::strcmp(argv[1], "--measure-container-hot") == 0;
        invalidate_artifact_file_cache(path);
        const int iterations = hot ? 4 : 1;
        for (int iteration = 0; iteration < iterations; ++iteration) {
        const auto start = std::chrono::steady_clock::now();
        ModelContainerPackage package;
        ModelContainerReadStatistics stats;
        std::string error;
        if (!ModelContainerIndexReader::read(path, package, &stats, &error)) {
            std::cerr << error << '\n'; return 1;
        }
        const auto decode = std::chrono::steady_clock::now();
        std::shared_ptr<ModelAsset> model;
        std::vector<std::shared_ptr<MeshAsset>> meshes;
        ArtifactLoadStatistics decode_stats;
        if (!unpack_model_container_model(package, model, &error) ||
            !unpack_model_container_meshes(package, meshes, &error, &decode_stats)) {
            std::cerr << error << '\n'; return 1;
        }
        const auto end = std::chrono::steady_clock::now();
        std::cout << "ContainerColdLoad FileOpenCount=" << stats.file.file_open_count
                  << " ReadCallCount=" << stats.file.read_call_count << " ReadBytes=" << stats.file.read_bytes
                  << " PayloadBytes=" << package.payload_bytes().size() << " Meshes=" << meshes.size()
                  << " CopyBytes=" << decode_stats.copy_bytes + stats.copy_bytes
                  << " CopyCount=" << decode_stats.copy_count + stats.copy_count
                  << " LockWaitMs=" << stats.file.lock_wait_milliseconds
                  << " DeserializeMs=" << std::chrono::duration<double,std::milli>(end-decode).count()
                  << " MetadataParseMs=" << stats.metadata_parse_milliseconds
                  << " TotalMs=" << std::chrono::duration<double,std::milli>(end-start).count() << '\n';
        std::cout << "CONTAINER_CACHE Iteration=" << iteration << " Warmup=" << (hot && iteration == 0)
            << " FileCacheHit=" << stats.file.cache_hit << " ChecksumCacheHit=" << stats.checksum_cache_hit << '\n';
        }
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[1], "--inspect-material") == 0) {
        MaterialAsset material;
        std::string error;
        if (!ModelArtifactReader::read(std::filesystem::u8path(argv[2]), material, &error)) {
            std::cerr << error << '\n';
            return 1;
        }
        std::cout << "Material UUID=" << material.handle.uuid
                  << " useVertexColors=" << material.use_vertex_colors
                  << " textures=" << material.textures.size() << '\n';
        return 0;
    }
    if (argc == 5 && std::strcmp(argv[1], "--registry-startup") == 0) {
        PersistentArtifactRegistry indexed;
        std::string error;
        const auto registry_path = std::filesystem::u8path(argv[4]);
        if (!indexed.load(registry_path, &error)) { std::cerr << error; return 1; }
        const auto cutoff = std::filesystem::last_write_time(registry_path);
        const auto start = std::chrono::steady_clock::now();
        if (!indexed.repair_from_disk(std::filesystem::u8path(argv[2]),
                std::filesystem::u8path(argv[3]), &error, cutoff)) {
            std::cerr << error; return 1;
        }
        std::cout << "Read-only Registry startup: Entries=" << indexed.entries().size()
            << " DependencyRebuild=" << indexed.last_dependency_rebuild_count()
            << " Ms=" << std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count() << '\n';
        return 0; // No Registry save or Project mutation in this diagnostic mode.
    }
    if (argc == 3 && (std::strcmp(argv[1], "--import-service") == 0 ||
            std::strcmp(argv[1], "--profile-import") == 0)) {
        const bool profile_only = std::strcmp(argv[1], "--profile-import") == 0;
        const auto root = std::filesystem::temp_directory_path() /
            ("sentwin-import-service-verification-" + std::to_string(
                 std::chrono::steady_clock::now().time_since_epoch().count()));
        ModelImportRequest request;
        request.source_path = std::filesystem::u8path(argv[2]);
        request.asset_root = root / "Assets";
        request.artifact_root = root / "Library/Artifacts";
        request.artifact_registry_path = root / "Library/ArtifactRegistry.nregistry";
        ModelImportService service;
        const auto service_started = std::chrono::steady_clock::now();
        auto result = service.import_model(request);
        const double service_ms = std::chrono::duration<double,std::milli>(
            std::chrono::steady_clock::now()-service_started).count();
        ModelImportCommitResult commit_result;
        std::string error;
        ModelImportTransaction transaction;
        const bool committed = profile_only ? result.success() : result.success() && transaction.commit(
            result.project_source_path, request.settings,
            result.import_result, commit_result, &error,
            request.artifact_root, request.artifact_registry_path);
        ModelSourceMeta meta;
        const bool valid = profile_only ? committed : committed &&
            load_model_source_meta(
                model_meta_path(result.project_source_path), meta, &error) &&
            !meta.model_artifact_uuid.empty() &&
            std::filesystem::exists(request.artifact_registry_path);
        if (!valid) {
            std::cerr << "Import/commit error: " << error << '\n';
            for (const auto& message : result.import_result.messages) {
                if (message.severity == ImportSeverity::Error)
                    std::cerr << message.code << ": " << message.message << '\n';
            }
        }
        std::cout << "Model Import Service: success=" << valid
                  << " artifacts=" << commit_result.artifact_count
                  << " source=" << result.project_source_path.string()
                  << '\n';
        const auto& stats = result.import_result.statistics;
        std::cout << "IMPORT_TIMING ParseMs=" << stats.parse_milliseconds
                  << " ConvertMs=" << stats.convert_milliseconds << " ServiceInclusiveMs=" << service_ms
                  << " WriteMs=" << commit_result.write_milliseconds << " VerifyMs=" << commit_result.verify_milliseconds
                  << " PublishMs=" << commit_result.publish_milliseconds << " RegistryMs=" << commit_result.registry_milliseconds
                  << " TransactionInclusiveMs=" << commit_result.total_milliseconds
                  << " Nodes=" << stats.node_count << " Meshes=" << stats.mesh_count << " Chunks=" << stats.chunk_count
                  << " Lods=" << stats.lod_count << " Meshlets=" << stats.meshlet_count
                  << " Vertices=" << stats.vertex_count << " Indices=" << stats.index_count
                  << " Materials=" << stats.material_count << " Textures=" << stats.texture_count
                  << " MeshConvertInclusiveMs=" << stats.mesh_conversion_milliseconds
                  << " MaterialConvertInclusiveMs=" << stats.material_conversion_milliseconds
                  << " NormalTangentMs=" << stats.normal_tangent_milliseconds
                  << " BoundsMs=" << stats.bounds_milliseconds
                  << " OptimizationInclusiveMs=" << stats.optimization_milliseconds
                  << " LodMs=" << stats.lod_milliseconds << " MeshletMs=" << stats.meshlet_milliseconds
                  << " TextureReadMs=" << stats.texture_read_milliseconds
                  << " TextureDecodeMs=" << stats.texture_decode_milliseconds
                  << " TextureMipMs=" << stats.texture_mip_milliseconds
                  << " DependencyMs=" << stats.dependency_milliseconds
                  << " TextureDecodeCalls=" << stats.texture_decode_calls
                  << " TextureCacheHits=" << stats.texture_cache_hits << '\n';
        uint64_t texture_hash = 14695981039346656037ull, texture_bytes = 0;
        for (const auto& texture : result.import_result.textures) {
            texture_bytes += texture->data.size();
            for (std::byte value : texture->data) { texture_hash ^= std::to_integer<uint8_t>(value); texture_hash *= 1099511628211ull; }
        }
        std::cout << "IMPORT_OUTPUT TextureBytes=" << texture_bytes << " TextureHash=" << texture_hash << '\n';
        std::error_code cleanup_error;
        std::filesystem::remove_all(root, cleanup_error);
        return valid ? 0 : 1;
    }
    if (argc == 3 && std::strcmp(argv[1], "--source") == 0) {
        AssimpMeshImporter importer;
        const auto imported = importer.import(
            std::filesystem::u8path(argv[2]), MeshImportSettings{});
        if (!imported.success || !imported.model) {
            for (const auto& message : imported.messages) {
                if (message.severity == ImportSeverity::Error)
                    std::cerr << message.code << ": " << message.message << '\n';
            }
            return 1;
        }
        ModelContainerPackage package;
        std::string error;
        if (!pack_model_container(
                *imported.model, imported.meshes, package, &error)) {
            std::cerr << "Cannot pack Model Container: " << error << '\n';
            return 1;
        }
        const auto path = std::filesystem::temp_directory_path() /
            ("sentwin-container-verification-" + std::to_string(
                 std::chrono::steady_clock::now().time_since_epoch().count()) +
             ".model");
        const bool written = ModelContainerIndexWriter::write(
            package, path, &error);
        ArtifactIdentity identity;
        ModelContainerIndex index;
        const bool valid = written &&
            read_artifact_identity(path, identity, &error) &&
            ModelContainerIndexReader::read(path, index, &error);
        if (valid) {
            std::cout << "Model Container: metadata="
                      << identity.header.metadata_size
                      << " meshes=" << index.meshes.size()
                      << " nodes=" << index.nodes.size()
                      << " chunks=" << index.chunks.size() << '\n';
        } else {
            std::cerr << "Model Container verification failed: " << error << '\n';
        }
        std::error_code cleanup_error;
        std::filesystem::remove(path, cleanup_error);
        return valid ? 0 : 1;
    }
    const auto root = std::filesystem::temp_directory_path() / "sentwin_artifact_roundtrip";
    std::error_code ec; std::filesystem::remove_all(root, ec);
    std::string error; bool passed = true;
    passed &= require(material_project_move_test(),"Material rename/move must use existing Project operations and preserve UUID/sidecar");
    MeshImportSettings default_color_settings;
    auto tinted_color_settings = default_color_settings;
    tinted_color_settings.use_vertex_colors = true;
    passed &= require(calculate_model_settings_hash(tinted_color_settings) !=
        calculate_model_settings_hash(default_color_settings),
        "Changing material vertex tint must invalidate the reimport settings hash");

    MaterialAsset material; material.handle.uuid="mat"; material.name="Red";
    material.base_color={1,0,0,0.5f}; material.metallic=0.7f;
    material.alpha_mode=AlphaMode::Blend; material.double_sided=true;
    material.use_vertex_colors = true;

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
    {
        ModelContainerIndex large_index = container_index;
        ModelContainerNodeEntry extra_node = large_index.nodes.front();
        extra_node.parent_index = 0;
        extra_node.mesh_indices.clear();
        extra_node.name.assign(1024, 'N');
        extra_node.source_node_path.assign(1024, 'P');
        large_index.nodes.insert(
            large_index.nodes.end(), 9000, extra_node);
        large_index.header.node_count =
            static_cast<uint32_t>(large_index.nodes.size());
        const auto large_path = root / "LargeMetadata.model";
        error.clear();
        passed &= require(ModelContainerIndexWriter::write(
            large_index, large_path, &error), error);
        ArtifactIdentity identity;
        error.clear();
        passed &= require(read_artifact_identity(
            large_path, identity, &error), error);
        passed &= require(
            identity.header.metadata_size > 16u * 1024u * 1024u,
            "Large Model Container test did not exceed the old metadata cap");
        ModelContainerIndex large_roundtrip;
        error.clear();
        passed &= require(ModelContainerIndexReader::read(
            large_path, large_roundtrip, &error), error);
        passed &= require(
            large_roundtrip.nodes.size() == large_index.nodes.size(),
            "Large Model Container metadata did not round-trip");
    }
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
        auto lowest_source=sentwin::editor::preview::create_model_preview_source({{"model",root/"PreviewLowest.model"}},{});
        auto lowest_index=lowest_source->read_index("model",error);
        if(lowest_index) {
            auto result=lowest_source->read_lowest_complete_lod(*lowest_index);
            passed &= require(result.payload && result.payload->draws[0].lod==coarse.level && coarse.level>0,"Lowest LOD selection regressed to LOD0");
        }else passed=false;
        auto source=sentwin::editor::preview::create_model_preview_source({{"model",root/"PackedContainer.model"}},{});
        {
            using namespace sentwin::editor::preview;
            PreviewPreparationLimits tiny;tiny.working_bytes=1;
            passed &= require(!source->read_index("model",error,tiny) && error.starts_with("PreviewBudget:"),"Metadata admission did not reject before large allocation");
            ModelContainerIndex bounded;
            passed &= require(!ModelContainerIndexReader::read_metadata_only(root/"PackedContainer.model",bounded,1,&error) &&
                error.starts_with("PreviewBudget:"),"Bounded identity read accepted oversized metadata");
        }
        auto index=source->read_index("model",error);
        passed &= require(index.has_value(),"Bounded preview metadata failed: "+error);
        if(index) {
            sentwin::editor::preview::PreviewPreparationLimits cancelled;
            cancelled.cancelled=std::make_shared<std::atomic<bool>>(true);
            passed &= require(!source->read_index("model",error,cancelled) && error=="Preview cancelled",
                "Cancelled metadata request must stop before I/O");
            const auto stopped=source->read_lowest_complete_lod(*index,cancelled);
            passed &= require(stopped.status==sentwin::editor::preview::ModelPreviewLoadStatus::Cancelled && !stopped.payload,
                "Real Model source must distinguish cancellation from invalid data");
            sentwin::editor::preview::PreviewPreparationLimits tiny;tiny.geometry_bytes=1;
            const auto rejected=source->read_lowest_complete_lod(*index,tiny);
            passed &= require(rejected.status==sentwin::editor::preview::ModelPreviewLoadStatus::BudgetExceeded && !rejected.payload,
                "Lowest complete LOD did not reject impossible upload budget");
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
    invalidate_artifact_file_cache(root/"PackedContainer.model");
    ModelContainerReadStatistics container_read_statistics;
    passed &= require(ModelContainerIndexReader::read(
        root/"PackedContainer.model", packed_roundtrip,
        &container_read_statistics, &error), error);
    passed &= require(
        std::ranges::equal(packed_roundtrip.payload_bytes(), container_package.payload_bytes()) &&
        packed_roundtrip.index.meshes[0].vertex_payload.offset ==
            packed_mesh.vertex_payload.offset &&
        packed_roundtrip.index.meshes[0].meshlet_payload.checksum ==
            packed_mesh.meshlet_payload.checksum,
        "Packed Model Container Payload Roundtrip failed");
    passed &= require(
        container_read_statistics.payload_range_request_count == 4 &&
        container_read_statistics.merged_payload_read_count == 1 &&
        container_read_statistics.file.file_open_count <= 1 &&
        container_read_statistics.metadata_parse_milliseconds >= 0 &&
        container_read_statistics.payload_read_bytes <=
            packed_roundtrip.payload_bytes().size() && packed_roundtrip.payload.empty() &&
        packed_roundtrip.shared_payload && container_read_statistics.copy_bytes == 0,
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
    {
        auto retained = packed_roundtrip;
        invalidate_artifact_file_cache(root/"PackedContainer.model");
        std::vector<std::shared_ptr<MeshAsset>> retained_meshes;
        passed &= require(unpack_model_container_meshes(retained, retained_meshes, &error),
            "Snapshot ownership did not survive byte-cache invalidation");
        passed &= require(ModelContainerIndexWriter::write(retained, root/"SnapshotRoundtrip.model", &error),
            "Writing a shared immutable payload failed");
        invalidate_artifact_file_cache(root/"PackedContainer.model");
        std::promise<void> begin;
        auto ready = begin.get_future().share();
        std::vector<std::future<ArtifactFileReadMetrics>> reads;
        for (int i=0; i<8; ++i) reads.push_back(std::async(std::launch::async, [&, ready] {
            ready.wait(); ArtifactFileSnapshot snapshot; ArtifactFileReadMetrics metrics; std::string diagnostic;
            if (!acquire_artifact_file_snapshot(root/"PackedContainer.model", snapshot, &metrics, &diagnostic))
                throw std::runtime_error(diagnostic);
            return metrics;
        }));
        begin.set_value();
        uint64_t opens=0;
        for(auto& read:reads) opens+=read.get().file_open_count;
        passed &= require(opens==1, "Concurrent snapshot requests did not coalesce into one physical open");
        ArtifactFileSnapshot old_snapshot, new_snapshot;
        passed &= require(acquire_artifact_file_snapshot(root/"PackedContainer.model", old_snapshot, nullptr, &error), error);
        invalidate_artifact_file_cache(root/"PackedContainer.model");
        CpuAssetCache snapshot_cache;
        CpuAssetCacheKey snapshot_key;
        std::string stale_error;
        passed &= require(!old_snapshot.current() && !snapshot_cache.artifact_key(
            old_snapshot, AssetType::Model, snapshot_key, &stale_error),
            "An invalidated immutable snapshot published a current CPU cache identity");
        passed &= require(acquire_artifact_file_snapshot(root/"PackedContainer.model", new_snapshot, nullptr, &error) &&
            new_snapshot.current() && snapshot_cache.artifact_key(new_snapshot, AssetType::Model, snapshot_key, &error),
            "A fresh snapshot did not recover after generation invalidation");
    }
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
    {
        CpuAssetCache concurrent_cache;
        std::promise<void> begin;
        auto ready = begin.get_future().share();
        std::vector<std::future<std::shared_ptr<MeshAsset>>> loads;
        for (int i=0; i<8; ++i) loads.push_back(std::async(std::launch::async, [&, ready] {
            ready.wait(); std::string diagnostic;
            return concurrent_cache.load_mesh(root/"Mesh.mesh", nullptr, nullptr, &diagnostic);
        }));
        begin.set_value();
        auto first = loads.front().get();
        passed &= require(first != nullptr, "Concurrent CPU mesh load failed");
        for (size_t i=1; i<loads.size(); ++i)
            passed &= require(loads[i].get()==first, "Concurrent CPU mesh requests did not share one decode");
        passed &= require(concurrent_cache.statistics().load_count==1, "Concurrent cache decoded more than once");
        concurrent_cache.clear();
        auto fresh = concurrent_cache.load_mesh(root/"Mesh.mesh", nullptr, nullptr, &error);
        passed &= require(fresh && fresh!=first, "Cache clear retained an obsolete decoded entry");
    }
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
    ArtifactLoadStatistics dependency_statistics;
    passed &= require(ModelArtifactReader::read(root/"Material.material",material2,&error,&dependency_statistics),error);
    passed &= require(material2.use_vertex_colors, "Material lost explicit vertex-color opt-in");
    {
        std::ifstream input(root/"Material.material", std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(input)), {});
        const auto key = bytes.find("useVertexColors");
        passed &= require(key != std::string::npos, "Missing vertex-color field");
        if (key != std::string::npos) {
            // Same byte length keeps the V1 header offsets intact while
            // emulating a pre-field artifact. No user files are modified.
            bytes.replace(key, 15, "unusedPropertyX");
            { std::ofstream output(root/"LegacyMaterial.material", std::ios::binary);
              output.write(bytes.data(), bytes.size()); }
            MaterialAsset legacy;
            passed &= require(ModelArtifactReader::read(root/"LegacyMaterial.material", legacy, &error) &&
                !legacy.use_vertex_colors && legacy.handle == material.handle &&
                legacy.textures.size() == material.textures.size(),
                "Old material must safely ignore vertex colors without changing identity/bindings");
        }
        auto plain = material;
        plain.use_vertex_colors = false;
        MaterialAsset restored;
        passed &= require(ModelArtifactWriter::write(plain, root/"PlainMaterial.material", &error) &&
            ModelArtifactReader::read(root/"PlainMaterial.material", restored, &error) &&
            !restored.use_vertex_colors, "Explicit vertex-color disable failed roundtrip");
    }
    passed &= require(ModelArtifactReader::read(root/"Texture.texture",texture2,&error,&dependency_statistics),error);
    passed &= require(dependency_statistics.file_read_milliseconds >= 0 &&
        (dependency_statistics.file_cache_hit || dependency_statistics.file_open_count > 0),
        "Material/Texture readers did not propagate existing Artifact file statistics");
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

    {
        // This suite also creates duplicate-UUID/corrupt artifacts elsewhere.
        // Isolate valid startup data so each cached UUID has one physical file.
        const auto startup_root = root / "startup-identity-cache";
        passed &= require(ModelArtifactWriter::write(model,startup_root/"Model.model",&error),error);
        passed &= require(ModelArtifactWriter::write(mesh,startup_root/"Mesh.mesh",&error),error);
        passed &= require(ModelArtifactWriter::write(material,startup_root/"Material.material",&error),error);
        passed &= require(ModelArtifactWriter::write(texture,startup_root/"Texture.texture",&error),error);
        PersistentArtifactRegistry repaired;
        passed &= require(repaired.repair_from_disk(root, startup_root, &error), error);
        const auto saved_dependencies = repaired.dependencies(model.handle.uuid);
        const auto cutoff = std::filesystem::file_time_type::clock::now();
        passed &= require(repaired.repair_from_disk(root, startup_root, &error, cutoff) &&
            repaired.last_dependency_rebuild_count()==0 &&
            repaired.dependencies(model.handle.uuid)==saved_dependencies,
            "Startup reparsed geometry or lost cached dependencies");
        const auto known = repaired.find(mesh.handle.uuid);
        passed &= require(known != nullptr, "Repair lost Mesh identity");
        if (known) {
            const auto mesh_path = startup_root / known->relative_path;
            const auto before = std::filesystem::last_write_time(mesh_path);
            std::filesystem::last_write_time(mesh_path,cutoff+std::chrono::seconds(2));
            passed &= require(repaired.repair_from_disk(root,startup_root,&error,cutoff) &&
                repaired.last_dependency_rebuild_count()==1,
                "Modified Artifact reused stale dependencies");
            std::filesystem::last_write_time(mesh_path,before);
        }
    }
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

    const auto transaction_root = root / std::filesystem::path(u8"中文 项目/transaction");
    std::filesystem::create_directories(transaction_root / "assets/models");
    const auto source_path = transaction_root / "assets/models" /
        std::filesystem::path(u8"地形1029.obj");
    std::ofstream(source_path) << "model source";
    ModelImportResult transaction_import;
    transaction_import.success = true;
    transaction_import.source_format = ModelSourceFormat::Obj;
    transaction_import.source_path = source_path;
    transaction_import.model = std::make_shared<ModelAsset>(model);
    transaction_import.model->source_path = source_path;
    transaction_import.model->name = sentwin::core::path_to_utf8(source_path.stem());
    transaction_import.model->nodes.front().name = "中文节点";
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
    ModelContainerPackage unicode_package;
    std::shared_ptr<ModelAsset> unicode_model;
    passed &= require(ModelContainerIndexReader::read(
        transaction_root / "Library/Artifacts" / model_owned_artifact_path(
            transaction_result.source_meta, transaction_result.source_meta.model_artifact_uuid, "models", ".model"),
        unicode_package, &error) &&
        unpack_model_container_model(unicode_package, unicode_model, &error) &&
        unicode_model->source_path == source_path &&
        unicode_model->name == transaction_import.model->name &&
        unicode_model->nodes.front().name == "中文节点" &&
        unicode_model->handle == transaction_import.model->handle,
        "Chinese Model Container path/name/UUID did not round-trip: " + error);
    const std::string obsolete_texture_uuid =
        transaction_import.textures.front()->handle.uuid;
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
    PersistentArtifactRegistry reimport_registry;
    passed &= require(reimport_registry.load(transaction_root / "Library/ArtifactRegistry.nregistry", &error) &&
        !reimport_registry.find(obsolete_texture_uuid),
        "Reimport still publishes an obsolete unreferenced Artifact");

    auto temporarily_missing_source = source_path;
    temporarily_missing_source += ".external-delete";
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
        << "Kd 1 0 0\nmap_Kd Pixel.ppm\n";
    const auto async_texture = async_source.parent_path() / "Pixel.ppm";
    { std::ofstream image(async_texture, std::ios::binary); image << "P6\n1 1\n255\n";
      const char pixel[3]{char(255), 0, 0}; image.write(pixel, 3); }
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

    ModelSourceMeta cache_meta;
    passed &= require(load_model_source_meta(model_meta_path(async_source), cache_meta, &error), error);
    const auto stable_uuid = cache_meta.model_artifact_uuid;
    const auto check_full = [&](const char* message) {
        ModelReimportCheck check;
        passed &= require(evaluate_model_reimport(async_source, async_request.settings,
            async_request.artifact_root, check, &error) && check.decision == ModelReimportDecision::FullImport,
            message);
    };
    for (int change = 0; change < 4; ++change) {
        auto changed = cache_meta;
        if (change == 0) changed.importer_version = kAssimpMeshImporterVersion - 1;
        if (change == 1) changed.target_platform = "different-target";
        if (change == 2) ++changed.texture_artifact_version;
        if (change == 3) changed.version = 2; // compatible identity, stale cache key
        passed &= require(save_model_source_meta(changed, model_meta_path(async_source), &error), error);
        check_full("Incompatible importer/platform/schema/legacy meta reused cached import");
    }
    passed &= require(save_model_source_meta(cache_meta, model_meta_path(async_source), &error), error);
    auto changed_settings = async_request.settings;
    changed_settings.source_unit_scale = 2.0f;
    ModelReimportCheck settings_check;
    passed &= require(evaluate_model_reimport(async_source, changed_settings, async_request.artifact_root,
        settings_check, &error) && settings_check.decision == ModelReimportDecision::FullImport,
        "Changed import settings reused cache");
    auto container_path = async_request.artifact_root /
        model_owned_artifact_path(cache_meta, stable_uuid, "models", ".model");
    const auto saved_time = std::filesystem::last_write_time(container_path);
    {
        std::fstream file(container_path, std::ios::binary | std::ios::in | std::ios::out);
        file.seekg(-1, std::ios::end); char byte{}; file.read(&byte, 1);
        byte ^= 0x40; file.seekp(-1, std::ios::end); file.write(&byte, 1);
    }
    std::filesystem::last_write_time(container_path, saved_time);
    check_full("Same-size/same-time corrupt payload was accepted as unchanged");
    // A real job repairs the corrupt artifact, preserving persistent UUIDs.
    ModelImportJob repair_job;
    passed &= require(repair_job.start(async_request, &error), error);
    while (!repair_job.result_ready()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    auto repaired = repair_job.take_result();
    passed &= require(repaired && repaired->success && !repaired->skipped_unchanged &&
        repaired->commit.source_meta.model_artifact_uuid == stable_uuid,
        "Corruption recovery failed or changed stable UUID");
    ModelImportJob canceled_job;
    passed &= require(canceled_job.start(async_request, &error), error);
    canceled_job.request_cancel();
    while (!canceled_job.result_ready()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    auto canceled = canceled_job.take_result();
    passed &= require(canceled && canceled->canceled && !canceled->success,
        "Canceled cache check reported successful reuse");

    std::ofstream(async_material, std::ios::trunc)
        << "newmtl Surface\n"
        << "Kd 0 1 0\nmap_Kd Pixel.ppm\n";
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
        !dependency_result->dependencies_only &&
        dependency_result->commit.artifact_count ==
            1 + dependency_result->import.import_result.materials.size() +
            dependency_result->import.import_result.textures.size(),
        "Material-library change incorrectly assumed stable mesh/material membership");

    if (!dependency_result || !dependency_result->success) {
        std::cerr << (dependency_result ? dependency_result->error : "No dependency job result");
        return 1;
    }
    container_path = async_request.artifact_root /
        model_owned_artifact_path(dependency_result->commit.source_meta, stable_uuid, "models", ".model");
    const auto geometry_before_texture_change = calculate_model_file_hash(container_path);
    { std::fstream image(async_texture, std::ios::binary | std::ios::in | std::ios::out);
      image.seekp(-1, std::ios::end); image.put(char(127)); }
    ModelReimportCheck texture_check;
    passed &= require(evaluate_model_reimport(async_source, async_request.settings,
        async_request.artifact_root, texture_check, &error) &&
        texture_check.decision == ModelReimportDecision::DependenciesOnly,
        "Texture content change did not invalidate dependency results");
    ModelImportJob texture_job;
    passed &= require(texture_job.start(async_request, &error), error);
    while (!texture_job.result_ready()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    auto texture_result = texture_job.take_result();
    passed &= require(texture_result && texture_result->success && texture_result->dependencies_only &&
        texture_result->commit.source_meta.model_artifact_uuid == stable_uuid &&
        async_request.artifact_root / model_owned_artifact_path(
            texture_result->commit.source_meta, stable_uuid, "models", ".model") == container_path &&
        calculate_model_file_hash(container_path) == geometry_before_texture_change,
        "Texture reimport changed geometry container or persistent identity");

    const auto registry_text = [&] {
        std::ifstream input(async_request.artifact_registry_path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), {});
    }();
    const auto published_model_hash = calculate_model_file_hash(container_path);
    const auto published_meta_hash = calculate_model_file_hash(model_meta_path(async_source));
    { std::ofstream broken(async_request.artifact_registry_path); broken << "broken registry"; }
    ModelImportJob failed_publish_job;
    passed &= require(failed_publish_job.start(async_request, &error), error);
    while (!failed_publish_job.result_ready()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    auto failed_publish = failed_publish_job.take_result();
    passed &= require(failed_publish && !failed_publish->success && !failed_publish->skipped_unchanged &&
        calculate_model_file_hash(container_path) == published_model_hash &&
        calculate_model_file_hash(model_meta_path(async_source)) == published_meta_hash,
        "Invalid Registry reused cache or failed transaction damaged prior valid publication");
    { std::ofstream restore(async_request.artifact_registry_path, std::ios::binary); restore << registry_text; }

    {
        using namespace sentwin::editor;
        auto context = sentwin::core::ProjectContext::legacy_development(async_root / "Project");
        context.assets_root = async_asset_root;
        // Start from the legacy Registry filename too; the move must preserve UUIDs
        // and publish a canonical incremental Registry without a full disk scan.
        const auto read_text = [](const auto& path) {
            std::ifstream input(path, std::ios::binary);
            return std::string((std::istreambuf_iterator<char>(input)), {});
        };
        std::ofstream(async_source.parent_path()/"Saved.scene") << "{scene test}";
        std::ofstream(async_source.parent_path()/"Saved.scene.meta") << "stable-scene-uuid";
        ProjectFileOperationRequest operation;
        operation.project = context;
        operation.source = async_source.parent_path();
        operation.destination = async_asset_root/std::filesystem::path(u8"中文 模型.v2");
        auto moved_folder = perform_project_file_operation(operation);
        passed &= require(moved_folder.success && moved_folder.directory &&
            !std::filesystem::exists(operation.source) &&
            read_text(operation.destination/"Saved.scene.meta") == "stable-scene-uuid",
            "Folder move did not preserve nested files/sidecar identity: " + moved_folder.error);
        ModelSourceMeta moved_meta;
        passed &= require(load_model_source_meta(model_meta_path(operation.destination/async_source.filename()), moved_meta, &error) &&
            moved_meta.source_path == operation.destination/async_source.filename() &&
            moved_meta.source_uuid == dependency_result->commit.source_meta.source_uuid,
            "Folder move did not update model metadata while preserving UUID");
        PersistentArtifactRegistry moved_registry;
        passed &= require(moved_registry.load(context.artifact_registry_path(), &error) &&
            moved_registry.find(moved_meta.model_artifact_uuid) &&
            moved_registry.find(moved_meta.model_artifact_uuid)->source_path == moved_meta.source_path,
            "Folder move left a dangling model Registry path");
        passed &= require(project_file_result_current(3, 3, false) &&
            !project_file_result_current(3, 4, false) && !project_file_result_current(3, 3, true),
            "Expired/closing project accepted a file operation result");
        passed &= require(project_file_remapped_path(moved_folder.source, moved_folder.destination,
            moved_folder.source, true) == moved_folder.destination,
            "Folder navigation remap retained a trailing dot and lost tree selection");
        const auto registry_bytes = read_text(context.artifact_registry_path());
        { std::ofstream broken(context.artifact_registry_path()); broken << "broken registry"; }
        operation.source = moved_folder.destination;
        operation.destination = async_asset_root/"RegistryFailure";
        passed &= require(!perform_project_file_operation(operation).success && std::filesystem::exists(operation.source),
            "Registry failure partially moved the folder");
        { std::ofstream restored(context.artifact_registry_path()); restored << registry_bytes; }
        // Keep another model's dependency usable when deleting this source folder.
        auto external_model = *moved_registry.find(moved_meta.model_artifact_uuid);
        external_model.uuid = "external-model"; external_model.source_uuid = "external-source";
        external_model.model_prefab = {};
        external_model.source_path = async_asset_root/"External.fbx";
        moved_registry.upsert(std::move(external_model));
        passed &= require(moved_registry.save(context.artifact_registry_path(), &error), error);
        operation.source = moved_folder.destination;
        operation.destination = operation.source/"child";
        const auto self_move = perform_project_file_operation(operation);
        if (self_move.success || !std::filesystem::exists(operation.source))
            std::cerr << "Self move source=" << sentwin::core::path_to_utf8(operation.source) << " result=" << self_move.error << '\n';
        passed &= require(!self_move.success && std::filesystem::exists(operation.source),
            "Folder was moved into itself");
        operation.destination = async_asset_root/"occupied";
        std::filesystem::create_directory(operation.destination);
        passed &= require(!perform_project_file_operation(operation).success && std::filesystem::exists(operation.source),
            "Folder move overwrote an existing destination");
        operation.destination = async_asset_root/"Cancelled";
        operation.cancelled = std::make_shared<std::atomic_bool>(true);
        passed &= require(perform_project_file_operation(operation).cancelled && std::filesystem::exists(operation.source) &&
            !std::filesystem::exists(operation.destination), "Cancelled folder operation changed disk state");
        operation.cancelled.reset();
        operation.source = async_asset_root;
        passed &= require(!perform_project_file_operation(operation).success, "Assets root could be moved/deleted");
        operation.source = async_asset_root.parent_path()/"assets-escape";
        std::filesystem::create_directory(operation.source);
        passed &= require(!perform_project_file_operation(operation).success, "Prefix-sibling escaped Assets boundary");
        operation.source = moved_folder.destination/"Saved.scene";
        operation.destination = moved_folder.destination/std::filesystem::path(u8"新场景.scene");
        auto occupied_meta = operation.destination; occupied_meta += ".meta";
        { std::ofstream output(occupied_meta); output << "other user metadata"; }
        passed &= require(!perform_project_file_operation(operation).success &&
            read_text(occupied_meta) == "other user metadata" && std::filesystem::exists(operation.source),
            "File rename overwrote another asset's metadata");
        std::filesystem::remove(occupied_meta);
        std::filesystem::permissions(operation.source, std::filesystem::perms::owner_read,
            std::filesystem::perm_options::replace);
        passed &= require(!perform_project_file_operation(operation).success && std::filesystem::exists(operation.source),
            "Read-only asset was moved");
        std::filesystem::permissions(operation.source, std::filesystem::perms::owner_all,
            std::filesystem::perm_options::replace);
        passed &= require(perform_project_file_operation(operation).success &&
            read_text(std::filesystem::path(operation.destination).concat(".meta")) == "stable-scene-uuid" &&
            !std::filesystem::exists(std::filesystem::path(operation.source).concat(".meta")),
            "Single file rename did not move its sidecar");
        operation.source = moved_folder.destination;
        operation.operation = ProjectFileOperation::Remove;
        const auto removed_folder = perform_project_file_operation(operation);
        passed &= require(removed_folder.success && !std::filesystem::exists(operation.source) &&
            std::filesystem::exists(removed_folder.recovery_path/async_source.filename()) &&
            std::filesystem::exists(model_meta_path(removed_folder.recovery_path/async_source.filename())),
            "Nonempty folder deletion lost recoverable data: " + removed_folder.error);
        PersistentArtifactRegistry removed_registry;
        passed &= require(removed_registry.load(context.artifact_registry_path(), &error) &&
            removed_registry.source_state(moved_meta.source_uuid) == ArtifactLifecycleState::Deleted &&
            !removed_registry.find(moved_meta.model_artifact_uuid),
            "Folder deletion did not tombstone the removed model");
        const auto relative_model = model_owned_artifact_path(moved_meta, moved_meta.model_artifact_uuid, "models", ".model");
        passed &= require(!std::filesystem::exists(context.artifact_root()/relative_model) &&
            std::filesystem::exists(removed_folder.recovery_path.parent_path()/"artifacts"/relative_model),
            "Deleted model container could be rediscovered on the next startup");
        // Container-format meshes live inside .model, not as invented Registry entries.
        for (const auto& uuid : moved_meta.material_artifact_uuids) {
            passed &= require(removed_registry.find(uuid) &&
                removed_registry.find(uuid)->state == ArtifactLifecycleState::Valid &&
                std::filesystem::exists(context.artifact_root()/removed_registry.find(uuid)->relative_path),
                "Source folder removal invalidated a preserved/shared dependency");
        }
        operation.source = async_asset_root/"Empty";
        std::filesystem::create_directory(operation.source);
        passed &= require(perform_project_file_operation(operation).success,
            "Empty folder deletion failed");
        const auto first_batch_file=async_asset_root/std::filesystem::path(u8"批量 空格 A.txt");
        const auto second_batch_file=async_asset_root/"Batch-B.txt";
        std::ofstream(first_batch_file)<<"first";
        std::ofstream(first_batch_file.string()+".meta")<<"sidecar";
        std::ofstream(second_batch_file)<<"second";
        operation.source=first_batch_file;
        const auto first_removed=perform_project_file_operation(operation);
        passed &= require(first_removed.success&&!std::filesystem::exists(first_batch_file)&&
            std::filesystem::exists(first_removed.recovery_path)&&
            std::filesystem::exists(first_removed.recovery_path.string()+".meta"),
            "Batch ordinary file removal did not preserve Unicode data and metadata for recovery");
        operation.source=async_asset_root/"Missing-Batch-Target.txt";
        passed &= require(!perform_project_file_operation(operation).success&&std::filesystem::exists(second_batch_file),
            "Failed batch item changed an unrelated remaining source");
        operation.source=second_batch_file;
        const auto second_removed=perform_project_file_operation(operation);
        passed &= require(second_removed.success&&second_removed.recovery_path!=first_removed.recovery_path&&
            std::filesystem::exists(first_removed.recovery_path),"Batch item recovery paths collided");
    }
    {
        const auto settings_root = root / std::filesystem::path(u8"导入 设置");
        const auto assets = settings_root / "Assets";
        std::filesystem::create_directories(assets);
        const auto source = assets / std::filesystem::path(u8"设备.obj");
        const auto pixel = assets / "Pixel.ppm";
        { std::ofstream obj(source); obj << "mtllib Source.mtl\no Device\nusemtl Surface\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n"; }
        { std::ofstream mtl(assets / "Source.mtl"); mtl << "newmtl Surface\nKd 1 0 0\nmap_Kd Pixel.ppm\n"; }
        { std::ofstream image(pixel, std::ios::binary); image << "P6\n1 1\n255\n"; const char data[3]{char(255), 0, 0}; image.write(data, 3); }
        ModelImportRequest request;
        request.source_path = source; request.asset_root = assets;
        request.artifact_root = settings_root / "Library/Artifacts";
        request.artifact_registry_path = settings_root / "Library/ArtifactRegistry.registry";
        request.settings.import_materials = false;
        request.settings.import_textures = false;
        request.use_saved_settings = false;
        const auto run = [&]() {
            ModelImportJob job;
            if (!job.start(request, &error)) return std::optional<ModelImportJobResult>{};
            while (!job.result_ready()) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            return job.take_result();
        };
        auto first = run();
        passed &= require(first && first->success && !first->import.import_result.materials.empty() &&
            first->import.import_result.textures.empty(), "Default display discarded source materials or processed disabled textures");
        ModelSourceMeta saved;
        passed &= require(load_model_source_meta(model_meta_path(source), saved, &error) && saved.import_settings &&
            !saved.import_settings->import_materials && !saved.texture_sources.empty() &&
            !saved.texture_sources.front().enabled && !saved.dependencies.empty(),
            "Per-model settings or disabled texture dependencies did not survive reopen");
        const auto source_uuid = saved.source_uuid;
        const auto material_ids = saved.material_artifact_uuids;
        request.settings = {}; // simulate changed project defaults
        request.use_saved_settings = true;
        auto unchanged = run();
        passed &= require(unchanged && unchanged->success && unchanged->skipped_unchanged,
            "Reimport overwrote saved settings with project defaults");
        request.settings = *saved.import_settings;
        request.settings.import_textures = true;
        request.settings.material_remaps[material_ids.back()] = "explicit-user-material-uuid";
        const auto custom_material = assets / "Override.mat";
        { std::ofstream file(custom_material); file << "material dependency A"; }
        request.material_override_paths["explicit-user-material-uuid"] = custom_material;
        request.use_saved_settings = false;
        auto mapped = run();
        passed &= require(mapped && mapped->success && !mapped->import.import_result.textures.empty() &&
            mapped->commit.source_meta.material_artifact_uuids == material_ids,
            "Applying UUID mapping changed source material identities");
        const auto texture_ids = mapped->commit.source_meta.texture_artifact_uuids;
        PersistentArtifactRegistry rebuilt_mappings;
        passed &= require(rebuilt_mappings.repair_from_disk(assets, request.artifact_root, &error), error);
        const auto mapped_dependencies = rebuilt_mappings.dependencies(mapped->commit.source_meta.model_artifact_uuid);
        passed &= require(std::find(mapped_dependencies.begin(), mapped_dependencies.end(),
            "explicit-user-material-uuid") != mapped_dependencies.end(),
            "Registry repair lost material override dependencies after reopen");
        { std::ofstream file(custom_material); file << "material dependency B"; }
        request.use_saved_settings = true;
        auto custom_changed = run();
        passed &= require(custom_changed && custom_changed->success && !custom_changed->skipped_unchanged &&
            custom_changed->commit.source_meta.import_settings->material_remaps == request.settings.material_remaps,
            "User material content change was ignored or lost UUID mappings on Reimport");
        const auto moved_pixel = assets / std::filesystem::path(u8"移动 贴图.ppm");
        std::filesystem::rename(pixel, moved_pixel);
        request.use_saved_settings = true;
        auto missing = run();
        passed &= require(missing && missing->success && !missing->commit.source_meta.texture_sources.empty() &&
            missing->commit.source_meta.texture_sources.front().missing,
            "Moved texture did not report a missing source reference");
        request.use_saved_settings = false;
        request.settings.texture_relocations["Pixel.ppm"] = sentwin::core::path_to_utf8(moved_pixel);
        auto relocated = run();
        passed &= require(relocated && relocated->success && !relocated->commit.source_meta.texture_sources.front().missing &&
            relocated->commit.source_meta.texture_artifact_uuids == texture_ids &&
            relocated->commit.source_meta.source_uuid == source_uuid &&
            relocated->commit.source_meta.import_settings->material_remaps == request.settings.material_remaps,
            "Explicit Chinese-path relocation lost texture identity, settings or UUID material mappings");
        request.settings.import_textures = false;
        auto disabled = run();
        request.settings.import_textures = true;
        auto enabled = run();
        passed &= require(disabled && disabled->success && enabled && enabled->success &&
            enabled->commit.source_meta.texture_artifact_uuids == texture_ids,
            "Disabling/re-enabling texture processing changed persistent texture UUIDs");
        passed &= require(load_model_source_meta(model_meta_path(source), saved, &error) && saved.import_settings &&
            saved.import_settings->texture_relocations == request.settings.texture_relocations,
            "Texture relocation settings did not survive save/reopen");
        saved.version = 3; saved.import_settings.reset();
        passed &= require(save_model_source_meta(saved, model_meta_path(source), &error), error);
        ModelSourceMeta legacy;
        ModelReimportCheck legacy_check;
        passed &= require(load_model_source_meta(model_meta_path(source), legacy, &error) && !legacy.import_settings &&
            legacy.source_uuid == source_uuid && evaluate_model_reimport(source, request.settings,
                request.artifact_root, legacy_check, &error) && legacy_check.decision == ModelReimportDecision::FullImport,
            "Legacy Meta failed compatibility/explicit reimport without losing source UUID");
    }
    std::filesystem::remove_all(root,ec);
    return passed ? 0 : 1;
}
