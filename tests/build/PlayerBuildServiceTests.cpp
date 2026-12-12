#include "build/PlayerBuildService.h"
#include "core/ProjectDescriptor.h"
#include "core/Utf8Path.h"
#include "core/Log.h"
#include "assets/AssetUuid.h"
#include "assets/AssetLoadJob.h"
#include "BuildVersion.h"
#include "scene/Scene.h"
#include "scene/MeshRendererComponent.h"
#include "assets/MaterialAssetSerializer.h"
#include "assets/import/AssimpMeshImporter.h"
#include "assets/import/ModelImportTransaction.h"
#include "assets/import/ModelImportService.h"
#include "assets/model/ModelPrefabData.h"
#include "assets/model/SkeletonAsset.h"
#include "assets/model/AnimationAsset.h"
#include "../assets/SkinRigFixture.h"
#include "assets/prefab/ModelPrefabVariant.h"
#include "scene/PrefabInstantiationService.h"
#include "scene/PrefabDataBuilder.h"
#include "scene/PrefabInstanceSyncService.h"
#include "player/PlayerSceneSession.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <thread>
#include <chrono>

namespace {
namespace fs = std::filesystem;
using namespace sentwin;
using Json = nlohmann::json;
using Status = build::PlayerBuildStatus;
using Stage = build::PlayerBuildStage;
void require(bool value, const std::string& message) { if (!value) throw std::runtime_error(message); }
void write(const fs::path& file, const std::string& value) {
    fs::create_directories(file.parent_path()); std::ofstream out(file, std::ios::binary); out << value;
    require(static_cast<bool>(out), "Fixture write failed");
}
void wait(build::PlayerBuildService& service) {
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (service.busy() && std::chrono::steady_clock::now() < limit) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    require(!service.busy(), "Build worker timeout");
}
build::PlayerBuildResult take(build::PlayerBuildService& service, const build::PlayerBuildRequest& r) {
    wait(service);
    auto result = service.try_take_result(r.data.dependency_request.project.project_uuid, r.build_generation);
    require(result.has_value(), "Expected structured result"); return std::move(*result);
}
build::PlayerBuildResult run(build::PlayerBuildRequest request) {
    build::PlayerBuildService service; require(service.start(request), "Start failed"); return take(service, request);
}
bool clean(const fs::path& root) {
    for (const auto& file : fs::directory_iterator(root))
        if (file.path().filename().wstring().starts_with(L".sentwin-build-") || file.path().filename().wstring().starts_with(L".sentwin-player-")) return false;
    return true;
}

core::ProjectContext gate_project(const fs::path& project_file) {
    core::ProjectDescriptor descriptor;
    std::string error;
    require(core::ProjectDescriptorSerializer::load(project_file, descriptor, &error), error);
    auto project = core::ProjectContext::legacy_development(project_file.parent_path(),
        descriptor.project_name, descriptor.project_uuid);
    project.project_file = project_file;
    return project;
}

scene::PrefabData gate_template(Scene& scene, const assets::ModelSourceMeta& meta) {
    const auto& manager = scene.asset_manager();
    const auto& registry = manager.persistent_artifact_registry();
    assets::ModelContainerIndex index;
    scene::PrefabData prefab;
    std::string error;
    require(registry.read_model_prefab(meta.model_prefab_uuid, manager.project_context().artifact_root(), index, &error), error);
    require(assets::prepare_model_prefab_template(index, meta.generation, index.name, prefab, &error), error);
    return prefab;
}

scene::PreparedPrefabInstance gate_instance(Scene& scene, const scene::PrefabData& prefab, const Transform& placement) {
    std::string error;
    auto ready = scene::PrefabInstantiationService::prepare(prefab, {}, scene.game_objects().size(), placement, &error);
    require(ready.has_value(), error);
    const auto restored = scene::restore_subtree(scene, ready->snapshot, {}, ready->snapshot.original_sibling_index);
    require(restored.success, restored.error);
    require(scene.attach_prefab_instance(ready->identity, false, std::make_shared<scene::PrefabData>(prefab)),
        "Generated Model Prefab association could not be created");
    return std::move(*ready);
}

void gate_camera(Scene& scene) {
    scene.create_empty_scene();
    const auto camera = scene.game_object_for_camera()->id();
    scene.game_object(camera)->component<TransformComponent>()->local_transform().position = {2, 3.8f, 14};
    scene.notify_game_object_changed(camera);
}

int prepare_gate_comparison(const fs::path& project_file, const fs::path& source, std::size_t count) {
    const auto project = gate_project(project_file);
    Log::init(project.logs_root, "SenTwinModelPrefabComparison", false);
    assets::ModelSourceMeta meta;
    require(assets::load_model_source_meta(assets::model_meta_path(project.assets_root / source), meta),
        "Comparison model is not published");
    Json evidence = Json::array();
    for (const bool generated : {false, true}) {
        Scene scene;
        scene.set_project_context(project);
        scene.initialize_asset_manager();
        scene.initialize_asset_registry();
        gate_camera(scene);
        std::optional<scene::PrefabData> prefab;
        if (generated) prefab = gate_template(scene, meta);
        const auto prepare_start = std::chrono::steady_clock::now();
        for (std::size_t i = 0; i < count; ++i) {
            Transform pose;
            pose.position = {4.f * float(i % 8), 0, -4.f * float(i / 8)};
            if (prefab) (void)gate_instance(scene, *prefab, pose);
            else {
                auto old = scene.make_game_object_snapshot(GameObjectSnapshotKind::Model);
                old.transform = pose;
                old.model->model_ref.uuid = meta.model_artifact_uuid;
                require(scene.restore_game_object_snapshot(old), "Legacy comparison instance");
            }
        }
        const auto begin = std::chrono::steady_clock::now();
        const auto name = (generated ? "GateGenerated-" : "GateLegacy-") + std::to_string(count) + ".scene";
        const auto path = project.assets_root / name;
        require(scene.save_to_file(path), "Comparison Scene save");
        const auto saved = std::chrono::steady_clock::now();
        require(scene.load_from_file(path), "Comparison Scene open");
        const auto elapsed = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        evidence.push_back({{"scene", name}, {"model", meta.model_artifact_uuid}, {"generation", meta.generation},
            {"objects", scene.game_objects().size()}, {"bytes", fs::file_size(path)}, {"instances", count},
            {"scene_prepare_ms", elapsed(prepare_start, begin)}, {"save_ms", elapsed(begin, saved)},
            {"open_ms", elapsed(saved, std::chrono::steady_clock::now())}});
    }
    write(project.project_root / ("GateComparison-" + std::to_string(count) + ".json"), evidence.dump(2));
    return 0;
}

int package_skin_rig(const fs::path& root, const fs::path& player, bool animated = false) {
    const auto project_file = root / "Rig.project";
    fs::create_directories(root);
    core::ProjectDescriptor descriptor;
    descriptor.project_name = "Model skin validation";
    descriptor.project_uuid = generate_asset_uuid();
    descriptor.engine_version = build::EngineVersion;
    std::string error;
    require(core::ProjectDescriptorSerializer::save(project_file, descriptor, &error), error);
    const auto project = gate_project(project_file);
    Log::init(project.logs_root, "SenTwinSkinValidation", false);

    assets::ModelImportRequest rig;
    rig.asset_root = project.assets_root;
    rig.source_path = project.assets_root / "Rig.gltf";
    rig.settings.enable_skinning = true;
    rig.settings.enable_model_animation = animated;
    if (animated) test::write_animated_rig(rig.source_path);
    else test::write_skin_rig(rig.source_path);
    auto candidate = assets::ModelImportService{}.import_model(rig, [&](const auto& path) {
        return assets::snapshot_model_import_input(path, rig.settings, {});
    });
    require(candidate.success(), candidate.import_result.messages.empty() ? "Rig import failed" :
        candidate.import_result.messages.back().message);
    assets::ModelImportCommitResult committed;
    assets::ModelImportCommitOptions options;
    options.asset_root = project.assets_root;
    require(assets::ModelImportTransaction{}.commit(rig.source_path, rig.settings, candidate.import_result, committed,
        &error, project.artifact_root(), project.artifact_registry_path(), options), error);
    const auto& meta = committed.source_meta;

    Scene scene;
    scene.set_project_context(project);
    scene.initialize_asset_manager();
    scene.initialize_asset_registry();
    scene.create_empty_scene();
    const auto camera = scene.game_object_for_camera()->id();
    scene.game_object(camera)->component<TransformComponent>()->local_transform().position = {0, 0, 5};
    scene.notify_game_object_changed(camera);
    const auto prefab = gate_template(scene, meta);
    const auto fabric = std::ranges::find_if(prefab.nodes, [&](const auto& node) {
        const auto* mesh = assets::prefab_node_mesh(prefab, node.id);
        return mesh && mesh->skeleton.valid();
    });
    const auto tip = std::ranges::find(prefab.nodes, "Tip joint", &scene::PrefabNodeData::name);
    require(fabric != prefab.nodes.end() && tip != prefab.nodes.end(), "Missing stable rig nodes");
    Transform placement;
    placement.position.x = -1.8f;
    const auto first = gate_instance(scene, prefab, placement);
    placement.position.x = 1.25f;
    const auto second = gate_instance(scene, prefab, placement);
    const auto id = [&](const auto& instance, const auto& node) {
        const auto part = std::ranges::find(instance.identity.nodes, node.id, &scene::PrefabInstanceNodeLink::prefab_node_id);
        require(part != instance.identity.nodes.end(), "Rig object identity missing");
        return part->game_object_id;
    };
    const auto left = id(first, *fabric), right = id(second, *fabric);
    const auto left_tip = id(first, *tip), right_tip = id(second, *tip);

    auto& manager = scene.asset_manager();
    assets::AssetLoadJob job;
    assets::ModelAssetLoadRequest load;
    load.model_uuid = meta.model_artifact_uuid;
    load.generated_prefab_uuid = meta.model_prefab_uuid;
    for (const auto& [uuid, row] : manager.persistent_artifact_registry().entries())
        load.artifact_paths.emplace(uuid, project.artifact_root() / row.relative_path);
    load.model_artifact_path = load.artifact_paths.at(load.model_uuid);
    require(job.start_model(manager.cpu_asset_cache(), std::move(load), &error) != nullptr, error);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!job.result_ready() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    auto result = job.take_result();
    require(result && result->skeleton && result->meshes.size() == 1, result ? result->error : "Rig load timed out");
    ModelInstanceCreateInfo resources;
    resources.model = result->model;
    resources.skeleton = result->skeleton;
    resources.animations = result->animations;
    resources.materials = result->materials;
    resources.textures = result->textures;
    for (const auto& mesh : result->meshes)
        resources.meshes.emplace(mesh->handle.uuid, ModelInstanceMeshBinding{mesh->handle,
            assets::make_mesh_render_metadata(*mesh), meta.generation, mesh});
    require(scene.publish_embedded_model(resources, meta.generation, result->embedded_slots, &error) != nullptr, error);
    job.mark_completed();
    const auto verify_pose = [&](float offset, float right_offset = 0.f) {
        scene.update(0);
        const auto& models = scene.extract_render_data().models;
        const auto a = std::ranges::find(models, left, &ModelRenderProxy::game_object_id);
        const auto b = std::ranges::find(models, right, &ModelRenderProxy::game_object_id);
        require(a != models.end() && b != models.end() && a->nodes.size() == 1 && b->nodes.size() == 1 &&
            a->mesh_ranges.size() == 1 && b->mesh_ranges.size() == 1 && a->mesh_ranges[0].skin_palette &&
            b->mesh_ranges[0].skin_palette && a->runtime_instance == b->runtime_instance,
            "Posed instances did not share one model resource with independent palettes");
        require(std::abs(a->nodes[0].world_bounds.max.x - (-1.2f + offset)) < 1e-4f &&
            std::abs(b->nodes[0].world_bounds.max.x - (1.85f + right_offset)) < 1e-4f,
            "Only the edited instance's posed Bounds should increase");
        const auto& vertices = result->meshes.front()->geometry.vertices;
        for (std::size_t i = 0; i < vertices.positions.size(); ++i) {
            const auto p = vertices.positions[i];
            const auto shifted = p + glm::vec3(p.x > 0 ? offset : 0, 0, 0);
            require(glm::distance(assets::skin_position(vertices, i, *a->mesh_ranges[0].skin_palette), shifted) < 1e-4f,
                "Scene palette produced a wrong vertex position");
        }
    };
    const auto left_root = first.identity.instance_root_id;
    const auto right_root = second.identity.instance_root_id;
    AssetHandle stretch;
    if (animated) {
        const auto clips = scene.model_animation_clips(left_root);
        const auto selected = std::ranges::find_if(clips, [](const auto& clip) { return clip->name == "Stretch"; });
        require(clips.size() == 2 && selected != clips.end(), "Published animation Clips did not reach the Scene");
        stretch = (*selected)->handle;
        require(scene.set_model_animation(left_root, scene::ModelAnimationPlayback{stretch, true, false}) &&
            scene.set_model_animation(right_root, scene::ModelAnimationPlayback{stretch, false, false, .15}),
            "Clip setup failed");
        scene.begin_play_runtime(1, 1);
        verify_pose(0);
        scene.update(.4f);
        verify_pose(.5f);
        require(scene.pause_runtime(), "Could not pause animated Scene");
        scene.update(.4f);
        verify_pose(.5f);
        require(scene.step_runtime(.25f), "Could not step animated Scene");
        verify_pose(1);
        require(scene.set_model_animation_running(right_root, true) && scene.step_runtime(.2f),
            "Could not step a second instance from its own offset");
        verify_pose(1, .4f);
        require(scene.set_model_animation_running(left_root, false), "Could not stop one Clip");
        verify_pose(0, .4f);
        require(scene.game_object(left_tip)->component<TransformComponent>()->local_transform().position.x == 0.f &&
            scene.game_object(right_tip)->component<TransformComponent>()->local_transform().position.x == 0.f,
            "Animation modified authored Transform");
        const auto posed_generation = scene.extract_render_data().generation;
        scene.begin_stop_runtime(2);
        verify_pose(0);
        require(scene.extract_render_data().generation > posed_generation,
            "Stop did not invalidate the published renderer pose");
        scene.cancel_play_runtime_enter();

        const AssetHandle missing{generate_asset_uuid()};
        require(scene.set_model_animation(left_root, scene::ModelAnimationPlayback{missing}), "Missing Clip setup failed");
        scene.begin_play_runtime(3, 2);
        scene.update(.4f);
        verify_pose(0);
        require(!scene.model_animation_diagnostic(left_root).empty() &&
            scene.prefab_instance_link(left_root)->animation->clip == missing,
            "Missing Clip lost its persistent reference or diagnostic");
        scene.begin_stop_runtime(4);
        scene.cancel_play_runtime_enter();
        require(scene.set_model_animation(left_root, scene::ModelAnimationPlayback{stretch, true, false}), "Clip restore failed");
    }
    for (const bool posed : (animated ? std::vector<bool>{false} : std::vector<bool>{false, true})) {
        const float offset = posed ? 1.f : 0.f;
        scene.game_object(left_tip)->component<TransformComponent>()->local_transform().position.x = offset;
        scene.notify_game_object_changed(left_tip);
        verify_pose(offset);
        const auto scene_name = fs::path(animated ? "Animated.scene" : (posed ? "Posed.scene" : "Bind.scene"));
        require(scene.save_to_file(project.assets_root / scene_name), "Rig Scene save failed");
        if (animated) {
            const auto saved = Json::parse(std::ifstream(project.assets_root / scene_name));
            const auto row = std::ranges::find_if(saved.at("game_objects"), [&](const auto& object) {
                return object.at("id") == left_root.value();
            });
            require(row != saved.at("game_objects").end() && row->at("model_animation").size() == 5 &&
                row->at("model_animation").at("clip") == stretch.uuid,
                "Scene animation serialization retained runtime-only state");
        }
        const auto scene_uuid = generate_asset_uuid();
        auto sidecar = project.assets_root / scene_name;
        sidecar += ".meta";
        write(sidecar, Json{{"version", 1}, {"assetType", "Scene"}, {"uuid", scene_uuid}}.dump());
        build::PlayerBuildRequest request;
        request.build_generation = 1;
        auto& data = request.data;
        auto& dep = data.dependency_request;
        dep.project = project;
        dep.asset_registry = manager.asset_registry();
        dep.artifact_registry = manager.artifact_registry();
        for (const auto& [uuid, row] : manager.persistent_artifact_registry().entries())
            dep.artifact_dependencies.push_back(row);
        require(dep.asset_registry.register_asset({{scene_uuid}, assets::AssetType::Scene, scene_name}) ==
            assets::AssetRegistrationResult::Added, "Could not register the rig Scene");
        dep.settings.project_uuid = project.project_uuid;
        dep.settings.product_name = "SenTwin Skin Validation";
        dep.settings.startup_scene_uuid = scene_uuid;
        dep.settings.scenes = {{scene_uuid, fs::path("Assets") / scene_name, true}};
        auto missing = dep;
        missing.artifact_registry.remove_uuid(meta.skeleton_artifact_uuid);
        require(!build::PlayerDependencyCollector::collect(missing).complete(), "Collector accepted a missing Skeleton");
        if (animated) {
            missing = dep;
            missing.artifact_registry.remove_uuid(stretch.uuid);
            require(!build::PlayerDependencyCollector::collect(missing).complete(), "Collector accepted a missing Clip");
        }
        data.project_generation = 1;
        data.output_directory = root.parent_path() / (animated ? "AnimatedPlayer" : (posed ? "PosedPlayer" : "BindPlayer"));
        data.editor_installation_root = player.parent_path().parent_path() / "Release";
        data.hub_installation_root = player.parent_path().parent_path() / "Hub" / "Release";
        request.player_file_roots = {player};
        for (const auto* name : {"SenTwinPlayer.exe", "vulkan-1.dll", "glfw3.dll", "nethost.dll", "spdlog.dll", "fmt.dll"})
            request.player_files.push_back({player / name, name});
        data.runtime_input_roots = {player};
        for (const auto* group : {"Shaders", "Fonts", "Licenses"})
            request.runtime_directories.push_back({player / "Data" / group, group});
        const auto built = run(request);
        require(built.success(), built.message);
        player::PlayerRuntimeContext runtime;
        auto status = player::resolve_player_runtime_context(data.output_directory / "SenTwinPlayer.exe", {}, runtime);
        require(status.success() && runtime.packaged_manifest, status.message);
        const auto& rows = runtime.packaged_manifest->resources;
        require(std::ranges::count(rows, assets::AssetType::Skeleton, &player::PlayerResourceRecord::type) == 1 &&
            std::ranges::none_of(rows, [](const auto& row) { return row.type == assets::AssetType::Mesh; }),
            "Package must contain one shared Skeleton and no duplicated embedded Mesh");
        if (animated)
            require(std::ranges::count(rows, assets::AssetType::Animation, &player::PlayerResourceRecord::type) == 2,
                "Package lost the shared animation Clip dependencies");
        player::PlayerSceneSession session;
        status = session.load(runtime, root / "Reopen");
        require(status.success(), status.message);
        const auto& loaded = session.render_scene();
        require(loaded.embedded_model_renderer(left) && loaded.embedded_model_renderer(right) &&
            loaded.prefab_instance_link(left_tip) && loaded.prefab_instance_link(right_tip) &&
            loaded.game_object(left_tip)->component<TransformComponent>()->local_transform().position.x == offset &&
            loaded.game_object(right_tip)->component<TransformComponent>()->local_transform().position.x == 0.f,
            "Save/reopen failed to preserve independent authored poses and stable IDs");
        if (animated)
            require(loaded.prefab_instance_link(left_root)->animation == scene.prefab_instance_link(left_root)->animation &&
                loaded.prefab_instance_link(right_root)->animation == scene.prefab_instance_link(right_root)->animation,
                "Saved Clip selection and instance playback parameters were lost");
        session.shutdown();
    }
    if (animated) test::write_animated_rig(rig.source_path, 1.25f);
    auto source = Json::parse(std::ifstream(rig.source_path));
    source["asset"]["generator"] = "Compatible rig reimport";
    write(rig.source_path, source.dump());
    auto reimport = assets::ModelImportService{}.import_model(rig, [&](const auto& path) {
        return assets::snapshot_model_import_input(path, rig.settings, {});
    });
    assets::ModelImportCommitResult next;
    require(reimport.success() && assets::ModelImportTransaction{}.commit(rig.source_path, rig.settings,
        reimport.import_result, next, &error, project.artifact_root(), project.artifact_registry_path(), options), error);
    require(manager.apply_model_import_completed(next.source_meta, &error), error);
    const auto merged = scene::PrefabInstanceSyncService::synchronize_generated_models(scene);
    require(merged.instances_updated == 2 && scene.embedded_model_renderer(left) && scene.embedded_model_renderer(right) &&
        scene.game_object(left_tip)->component<TransformComponent>()->local_transform().position.x == (animated ? 0.f : 1.f) &&
        scene.game_object(right_tip)->component<TransformComponent>()->local_transform().position.x == 0.f,
        "Compatible rig reimport changed the IDs or independent authored poses");
    if (animated) {
        require(scene.prefab_instance_link(left_root)->animation->clip == stretch &&
            std::ranges::find(next.source_meta.prefab_identities.at("animations"), stretch.uuid, &assets::ModelIdentityEvidence::id) !=
                next.source_meta.prefab_identities.at("animations").end(),
            "Reimport did not preserve the selected Clip UUID and authored settings");
        source["animations"].erase(0);
        write(rig.source_path, source.dump());
        auto removed = assets::ModelImportService{}.import_model(rig, [&](const auto& path) {
            return assets::snapshot_model_import_input(path, rig.settings, {});
        });
        assets::ModelImportCommitResult without_stretch;
        require(removed.success() && assets::ModelImportTransaction{}.commit(rig.source_path, rig.settings,
            removed.import_result, without_stretch, &error, project.artifact_root(), project.artifact_registry_path(), options), error);
        require(manager.apply_model_import_completed(without_stretch.source_meta, &error) &&
            scene::PrefabInstanceSyncService::synchronize_generated_models(scene).instances_updated == 2 &&
            scene.prefab_instance_link(left_root)->animation->clip == stretch &&
            !scene.model_animation_diagnostic(left_root).empty(),
            "Removing a source Clip rebound or discarded the saved selection");
    }
    std::cout << "Rig Scene posed Bounds, shared resources, pose persistence, Reimport and package closure passed\n";
    return 0;
}

int package_model_prefab(const fs::path& project_file, const fs::path& player, const fs::path& output,
    bool variants, bool nested) {
    build::PlayerBuildRequest request;
    request.build_generation = 1;
    auto& data = request.data;
    auto& dep = data.dependency_request;
    dep.project = gate_project(project_file);
    const auto& project = dep.project;
    require(project.project_root.filename() == "resource-acceptance-model-prefab-placement",
        "Expected the isolated model Prefab placement fixture");
    Log::init(project.logs_root, "SenTwinModelPrefabPackageTests", false);
    Scene scene;
    scene.set_project_context(project);
    scene.initialize_asset_manager();
    scene.initialize_asset_registry();
    gate_camera(scene);
    assets::ModelSourceMeta meta;
    require(assets::load_model_source_meta(project.assets_root / "Parts.gltf.meta", meta), "Published model source metadata");
    const auto prefab = gate_template(scene, meta);
    const auto suffix = generate_asset_uuid();
    const auto texture_path = fs::path("Gate-" + suffix + ".texture");
    assets::TextureAsset texture;
    texture.handle.uuid = generate_asset_uuid();
    texture.name = "Fixture override texture";
    texture.width = texture.height = 1;
    texture.format = assets::PixelFormat::Rgba8Srgb;
    texture.color_space = assets::ColorSpace::Srgb;
    texture.usage = assets::TextureUsage::Color;
    texture.data = {std::byte{0xff}, std::byte{0x30}, std::byte{0x20}, std::byte{0xff}};
    texture.mip_levels = {{1, 1, 1, 0, 0, 0, 4}};
    std::string error;
    require(assets::ModelArtifactWriter::write(texture, project.artifact_root() / texture_path, &error), error);
    MaterialAsset material;
    material.handle.uuid = generate_asset_uuid();
    material.name = "Fixture instance-only material";
    assets::MaterialTextureBinding color;
    color.semantic = assets::MaterialTextureSemantic::BaseColor;
    color.texture_ref = texture.handle;
    material.textures.push_back(color);
    const auto material_path = fs::path("Gate-" + suffix + ".mat");
    require(MaterialAssetSerializer::save(material, project.assets_root / material_path, &error), error);
    const auto mapped = scene.asset_manager().asset_registry().find_by_path("Mapped.mat")->handle;
    auto template_a = prefab;
    auto template_b = prefab;
    std::vector<assets::AssetRegistryEntry> variant_rows;
    const auto geometry = std::ranges::find_if(prefab.nodes, [&](const auto& node) {
        return assets::prefab_node_mesh(prefab, node.id) != nullptr;
    });
    require(geometry != prefab.nodes.end(), "Generated model has no part");
    const auto& authored_slot = assets::prefab_node_mesh(prefab, geometry->id)->slots.front();
    if (variants) {
        const auto make_variant = [&](const std::string& name, const AssetHandle& uuid, scene::PrefabData& effective) {
            assets::ModelPrefabVariant variant{{generate_asset_uuid()}, prefab.asset_uuid, name, meta.generation,
                {{geometry->id, authored_slot.slot_id, authored_slot.mesh, uuid}}};
            const auto path = fs::path(name + "-" + suffix + ".prefab");
            const auto& registry = scene.asset_manager().persistent_artifact_registry();
            require(assets::PrefabAssetSerializer::create_variant(variant, project.assets_root / path, &error) &&
                assets::resolve_model_prefab_variant(variant, registry, project.artifact_root(), effective, &error), error);
            variant_rows.push_back({variant.asset, assets::AssetType::Prefab, path});
        };
        if (!nested) make_variant("Variant A", mapped, template_a);
        make_variant("Variant B", material.handle, template_b);
    }
    const auto a = gate_instance(scene, template_a, Transform{});
    Transform second;
    second.position.x = 4;
    const auto b = gate_instance(scene, template_b, second);
    const auto part = std::ranges::find(a.identity.nodes, geometry->id, &scene::PrefabInstanceNodeLink::prefab_node_id);
    const auto part_b = std::ranges::find(b.identity.nodes, geometry->id, &scene::PrefabInstanceNodeLink::prefab_node_id);
    require(part != a.identity.nodes.end() && part_b != b.identity.nodes.end(), "Packaged part identity is unavailable");
    auto* authored = scene.game_object(part->game_object_id);
    authored->component<TransformComponent>()->local_transform().position.x += .25f;
    scene.notify_game_object_changed(authored->id());
    const auto edited_position = authored->component<TransformComponent>()->local_transform().position;
    auto* mesh = authored->component<MeshRendererComponent>();
    const auto& slot = authored_slot.slot_id;
    const auto scene_material = variants ? scene.asset_manager().asset_registry().find_by_path("Override.mat")->handle :
        material.handle;
    mesh->set_embedded_material_override(slot, scene_material.uuid);
    GameObjectId outer_id;
    AssetHandle outer_asset;
    if (nested) {
        auto& outer = scene.create_game_object("Nested assembly");
        outer_id = outer.id();
        outer.add_component<TransformComponent>();
        require(scene.set_game_object_parent_at(a.identity.instance_root_id, outer_id, 0) &&
            scene.set_game_object_parent_at(b.identity.instance_root_id, outer_id, 1),
            "Could not form the nested assembly");
        outer_asset.uuid = generate_asset_uuid();
        const auto captured = scene::PrefabDataBuilder::build(scene, outer_id, outer_asset);
        require(captured.success() && captured.data->nested_models.size() == 2, captured.diagnostic);
        const auto relative = fs::path("Assembly-" + suffix + ".prefab");
        require(assets::PrefabAssetSerializer::save(*captured.data, project.assets_root / relative, &error), error);
        scene::PrefabInstanceIdentity identity{outer_asset, outer_id, {{captured.data->root_node_id, outer_id}}};
        require(scene.attach_nested_prefab_source(identity, std::make_shared<scene::PrefabData>(*captured.data),
            1, captured.game_object_to_prefab_node), "Could not link the nested assembly");
        variant_rows.push_back({outer_asset, assets::AssetType::Prefab, relative});
    }

    const auto scene_name = fs::path("PackageGate-" + suffix + ".scene");
    const auto scene_path = project.assets_root / scene_name;
    require(scene.save_to_file(scene_path), "Scene with generated instances could not be saved");
    const auto scene_uuid = generate_asset_uuid();
    auto sidecar = scene_path; sidecar += ".meta";
    write(sidecar, Json{{"version", 1}, {"assetType", "Scene"}, {"uuid", scene_uuid}}.dump());
    dep.asset_registry = scene.asset_manager().asset_registry();
    dep.artifact_registry = scene.asset_manager().artifact_registry();
    for (const auto& [uuid, entry] : scene.asset_manager().persistent_artifact_registry().entries())
        dep.artifact_dependencies.push_back(entry);
    const auto add = [](auto& registry, assets::AssetRegistryEntry entry) {
        require(registry.register_asset(entry) == assets::AssetRegistrationResult::Added, "Publishing fixture registry entry");
    };
    add(dep.asset_registry, {{scene_uuid}, assets::AssetType::Scene, scene_name});
    add(dep.asset_registry, {material.handle, assets::AssetType::Material, material_path});
    for (const auto& row : variant_rows) add(dep.asset_registry, row);
    add(dep.artifact_registry, {texture.handle, assets::AssetType::Texture, texture_path});
    dep.artifact_dependencies.push_back({texture.handle.uuid, assets::AssetType::Texture, texture_path,
        {}, {}, {}, assets::kTextureArtifactFormatVersion});
    dep.settings.project_uuid = project.project_uuid;
    dep.settings.product_name = "SenTwin Model Prefab Package Validation";
    dep.settings.startup_scene_uuid = scene_uuid;
    dep.settings.scenes = {{scene_uuid, fs::path("Assets") / scene_name, true}};

    data.project_generation = 1;
    data.output_directory = output;
    data.editor_installation_root = player.parent_path().parent_path() / "Release";
    data.hub_installation_root = player.parent_path().parent_path() / "Hub" / "Release";
    request.player_file_roots = {player};
    for (const auto* name : {"SenTwinPlayer.exe", "vulkan-1.dll", "glfw3.dll", "nethost.dll", "spdlog.dll", "fmt.dll"})
        request.player_files.push_back({player / name, name});
    data.runtime_input_roots = {player};
    for (const auto* group : {"Shaders", "Fonts", "Licenses"})
        request.runtime_directories.push_back({player / "Data" / group, group});

    auto stale = request;
    for (auto& entry : stale.data.dependency_request.artifact_dependencies)
        if (entry.uuid == meta.model_artifact_uuid) entry.model_generation = "expired-generation";
    const auto refused = run(std::move(stale));
    require(refused.status == Status::PreflightFailed && !fs::exists(output), "Stale generation must fail preflight without output");
    auto missing = dep;
    missing.artifact_registry.remove_uuid(texture.handle.uuid);
    require(!build::PlayerDependencyCollector::collect(missing).complete(),
        "Collector omitted a texture referenced through authored material");
    const auto result = run(request);
    require(result.success(), result.message);
    player::PlayerRuntimeContext runtime;
    auto status = player::resolve_player_runtime_context(output / "SenTwinPlayer.exe", {}, runtime);
    require(status.success() && runtime.packaged_manifest, status.message);
    const auto& resources = runtime.packaged_manifest->resources;
    const auto model = std::ranges::find(resources, meta.model_artifact_uuid, &player::PlayerResourceRecord::asset_uuid);
    require(model != resources.end() && model->model_prefab_uuid == meta.model_prefab_uuid &&
        model->model_generation == meta.generation, "Model Prefab publication identity did not survive staging");
    require(std::ranges::none_of(resources, [](const auto& row) { return row.type == assets::AssetType::Mesh; }) &&
        std::ranges::find(resources, material.handle.uuid, &player::PlayerResourceRecord::asset_uuid) != resources.end() &&
        std::ranges::find(resources, texture.handle.uuid, &player::PlayerResourceRecord::asset_uuid) != resources.end(),
        "Packaged resource closure is missing authored dependencies or duplicated embedded meshes");
    if (variants) {
        require(std::ranges::count(resources, assets::AssetType::Prefab, &player::PlayerResourceRecord::type) == 2,
            "Package did not include exactly two Variant assets");
        const auto variant = std::ranges::find(resources, template_b.asset_uuid.uuid, &player::PlayerResourceRecord::asset_uuid);
        require(variant != resources.end() && variant->format_version == 2 &&
            std::ranges::find(variant->dependencies, material.handle.uuid) != variant->dependencies.end() &&
            std::ranges::find(variant->dependencies, meta.model_artifact_uuid) != variant->dependencies.end(),
            "Variant row does not own the container and texture-bearing material dependencies");
    }
    player::PlayerSceneSession session;
    status = session.load(runtime, output.parent_path() / ("session-" + suffix));
    require(status.success(), status.message);
    const auto& loaded = session.render_scene();
    const auto* link = loaded.prefab_instance_link(authored->id());
    const auto* loaded_mesh = loaded.embedded_model_renderer(authored->id());
    require(loaded.game_object(a.identity.instance_root_id) && loaded.game_object(b.identity.instance_root_id) &&
        link && !link->missing_prefab && link->prefab_node_id == part->prefab_node_id &&
        loaded_mesh && loaded_mesh->embedded_model()->material_overrides.at(slot) == scene_material.uuid &&
        loaded.game_object(authored->id())->component<TransformComponent>()->local_transform().position == edited_position,
        "Packaged Scene did not preserve generated IDs, model association, Transform and slot override");
    if (variants) {
        const auto* other = loaded.embedded_model_renderer(part_b->game_object_id);
        require(link->prefab_asset_uuid == template_a.asset_uuid && other &&
            loaded.prefab_instance_link(part_b->game_object_id)->prefab_asset_uuid == template_b.asset_uuid &&
            loaded_mesh->embedded_model()->find_slot(slot)->material ==
                assets::prefab_node_mesh(template_a, geometry->id)->find_slot(slot)->material &&
            other->embedded_model()->find_slot(slot)->material == material.handle &&
            loaded.asset_manager().loaded_material_asset(material.handle.uuid) &&
            other->embedded_model()->material_overrides.empty(),
            "Packaged Scene changed the inherited and explicit material layers");
    }
    if (nested) {
        const auto* outer = loaded.prefab_instance_link(outer_id);
        const auto* first = loaded.prefab_instance_link(a.identity.instance_root_id);
        const auto* second = loaded.prefab_instance_link(b.identity.instance_root_id);
        const auto row = std::ranges::find(resources, outer_asset.uuid, &player::PlayerResourceRecord::asset_uuid);
        require(outer && outer->prefab_asset_uuid == outer_asset && first && second &&
            first->outer_instance_root_id == outer_id && second->outer_instance_root_id == outer_id &&
            first->outer_occurrence != second->outer_occurrence &&
            row != resources.end() && row->format_version == scene::kNestedPrefabDataVersion &&
            std::ranges::find(row->dependencies, template_b.asset_uuid.uuid) != row->dependencies.end(),
            "Package did not retain the outer asset, both occurrences and the nested Variant dependency");
    }
    session.shutdown();
    std::cout << "Generated Model Prefab package and standalone Scene identity verified\n";
    return 0;
}
}
#include "PbrAcceptanceFixture.h"
#include <cstdlib>
int wmain(int argc, wchar_t** argv) {
    if (argc == 4 && (std::wstring_view(argv[1]) == L"--skin-rig-package" ||
        std::wstring_view(argv[1]) == L"--animation-rig-package")) {
        try {
            return package_skin_rig(fs::absolute(argv[2]), fs::absolute(argv[3]),
                std::wstring_view(argv[1]) == L"--animation-rig-package");
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    if (argc == 5 && (std::wstring_view(argv[1]) == L"--model-prefab-package" ||
            std::wstring_view(argv[1]) == L"--model-prefab-variant-package" ||
            std::wstring_view(argv[1]) == L"--model-prefab-nested-package" ||
            std::wstring_view(argv[1]) == L"--model-prefab-compare")) {
        try {
            if (std::wstring_view(argv[1]) != L"--model-prefab-compare")
                return package_model_prefab(fs::absolute(argv[2]), fs::absolute(argv[3]), fs::absolute(argv[4]),
                    std::wstring_view(argv[1]) != L"--model-prefab-package",
                    std::wstring_view(argv[1]) == L"--model-prefab-nested-package");
            const auto count = std::stoul(argv[4]);
            require(count > 0 && count <= 64, "Comparison fixture supports 1 to 64 placements");
            return prepare_gate_comparison(fs::absolute(argv[2]), fs::path(argv[3]), count);
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    // Retained acceptance fixture: REAL build service, runtime files and Scene,
    // not the synthetic orchestration files used by the unit tests below.
    if(argc==4 && (std::wstring_view(argv[1])==L"--local-shadows" || std::wstring_view(argv[1])==L"--spot-shadows" || std::wstring_view(argv[1])==L"--local-lights" || std::wstring_view(argv[1])==L"--model-boundary" || std::wstring_view(argv[1])==L"--hdr-display" || std::wstring_view(argv[1])==L"--pbr")) {
        try {
            const bool local_shadows=std::wstring_view(argv[1])==L"--local-shadows";
            const bool spot_shadows=std::wstring_view(argv[1])==L"--spot-shadows"||local_shadows;
            const bool pbr=std::wstring_view(argv[1])==L"--pbr";
            const bool hdr_display=std::wstring_view(argv[1])==L"--hdr-display"||pbr||spot_shadows;
            const bool model_boundary=std::wstring_view(argv[1])==L"--model-boundary" || hdr_display;
            const fs::path workspace=fs::absolute(argv[2]), root=fs::absolute(argv[3]);
            require(!fs::exists(root),"Acceptance output already exists; choose a new directory");
            const auto* selected_configuration=std::getenv("SENTWIN_ACCEPTANCE_CONFIGURATION");
            const std::string configuration=selected_configuration?selected_configuration:"Debug";
            require(configuration=="Debug"||configuration=="Release","Invalid acceptance runtime configuration");
            build::PlayerBuildRequest request; request.build_generation=1;
            auto& data=request.data; auto& dep=data.dependency_request;
            dep.project=core::ProjectContext::legacy_development(root/"Project",pbr?"SenTwin PBR Lab":"SenTwin Local Lighting",generate_asset_uuid());
            dep.project.project_file=dep.project.project_root/(pbr?"PbrLab.project":"LocalLighting.project");
            require(dep.project.ensure_writable_directories(),"Acceptance project directories");
            core::ProjectDescriptor descriptor;
            descriptor.project_uuid=dep.project.project_uuid; descriptor.project_name=dep.project.project_name;
            descriptor.engine_version=sentwin::build::EngineVersion;
            require(core::ProjectDescriptorSerializer::save(dep.project.project_file,descriptor),"Acceptance project");
            Log::init(root/"validation-logs","SenTwinLocalLightingPackage",false);
            Scene scene; scene.set_project_context(dep.project); scene.initialize_asset_manager();
            if(hdr_display)scene.set_display_settings({scene::ToneMapping::FilmicFit,spot_shadows?0.f:1.5f});
            MaterialAsset neutral; neutral.handle.uuid=generate_asset_uuid();neutral.name="Neutral";
            neutral.material.base_color={.25f,.25f,.25f};neutral.material.roughness=.7f;
            const auto material_file=dep.project.assets_root/"Neutral.mat";
            require(MaterialAssetSerializer::save(neutral,material_file),"Acceptance shared material");
            write(fs::path(material_file.wstring()+L".meta"),Json{{"version",1},{"assetType","Material"},{"uuid",neutral.handle.uuid}}.dump(2));
            assets::AssetRegistryEntry material_entry;material_entry.handle=neutral.handle;
            material_entry.type=assets::AssetType::Material;material_entry.relative_path="Neutral.mat";
            require(dep.asset_registry.register_asset(material_entry)==assets::AssetRegistrationResult::Added,"Acceptance material registry");
            auto add=[&](GameObjectSnapshot snapshot){require(scene.restore_game_object_snapshot(snapshot),"Acceptance object");};
            auto camera=scene.make_game_object_snapshot(GameObjectSnapshotKind::Camera);
            camera.transform.position=pbr?glm::vec3(0,4.5f,15):glm::vec3(0,3,8); camera.transform.set_euler_radians({glm::radians(pbr?-10.f:-15.f),0,0}); add(camera);
            auto sun=scene.make_game_object_snapshot(GameObjectSnapshotKind::DirectionalLight);
            if(local_shadows||pbr){sun.name="Directional Shadow";sun.directional_light->intensity=.7f;
                sun.transform.set_euler_radians({glm::radians(-45.f),glm::radians(25.f),0});}
            else sun.directional_light->intensity=.05f; add(sun);
            auto floor=scene.make_game_object_snapshot(GameObjectSnapshotKind::Primitive);
            floor.name="Ground";floor.primitive->type=PrimitiveMeshType::Plane;
            floor.primitive->material_ref=neutral.handle;floor.primitive->material=neutral.material;
            floor.transform.position={0,-.5f,0}; floor.transform.scale={12,1,12}; add(floor);
            auto cube=scene.make_game_object_snapshot(GameObjectSnapshotKind::Primitive);
            cube.primitive->material_ref=neutral.handle;cube.primitive->material=neutral.material;if(!pbr)add(cube);
            auto point=scene.make_game_object_snapshot(GameObjectSnapshotKind::PointLight);
            point.transform.position={-2,2,1}; point.point_light->color={1,0,0}; point.point_light->intensity=6; point.point_light->range=7;
            if(local_shadows||pbr){point.name="Point Shadow";point.point_light->shadow.cast_shadows=true;point.point_light->shadow.resolution=512;}
            add(point);
            auto spot=scene.make_game_object_snapshot(GameObjectSnapshotKind::SpotLight);
            spot.transform.position={2,3,2}; spot.transform.set_euler_radians({glm::radians(-60.f),0,0});
            spot.spot_light->color={0,0,1}; spot.spot_light->intensity=12; spot.spot_light->range=8;
            spot.spot_light->inner_spot_angle=25; spot.spot_light->outer_spot_angle=50;
            if(spot_shadows){spot.name="Spot Shadow";spot.transform.position={0,4,2};spot.transform.set_euler_radians({glm::radians(-63.435f),0,0});
                spot.spot_light->color={1,.9f,.75f};spot.spot_light->intensity=25;spot.spot_light->range=12;
                spot.spot_light->inner_spot_angle=40;spot.spot_light->outer_spot_angle=70;spot.spot_light->shadow.cast_shadows=true;}
            if(pbr){spot.name="Spot Shadow";spot.spot_light->shadow.cast_shadows=true;spot.spot_light->shadow.resolution=512;
                spot.transform.position={3,5,4};spot.spot_light->color={.5f,.75f,1};spot.spot_light->outer_spot_angle=70;}
            add(spot);
            const AssetHandle shadow_mask_texture{generate_asset_uuid()};
            if(model_boundary) {
                // Production importer + transaction + packaged runtime loader,
                // two Scene objects share the same imported Chunk resources.
                const auto source=dep.project.assets_root/"ImportedPlane.obj";
                fs::copy_file(workspace/"build/sentwin/tests/point-light-plane.obj",source);
                assets::MeshImportSettings settings;settings.import_textures=false;
                settings.max_triangles_per_chunk=1;
                assets::AssimpMeshImporter importer;auto imported=importer.import(source,settings);
                require(imported.success && imported.model && !imported.meshes.empty(),"Boundary fixture production import");
                if(local_shadows)for(auto& material:imported.materials){material->alpha_mode=assets::AlphaMode::Mask;material->alpha_cutoff=.5f;material->double_sided=true;
                    assets::MaterialTextureBinding binding;binding.semantic=assets::MaterialTextureSemantic::BaseColor;binding.texture_ref=shadow_mask_texture;
                    material->textures={binding};}
                assets::ModelImportTransaction transaction;assets::ModelImportCommitResult committed;std::string import_error;
                require(transaction.commit(source,settings,imported,committed,&import_error,
                    dep.project.artifact_root(),dep.project.artifact_registry_path()),import_error);
                assets::PersistentArtifactRegistry registry;require(registry.load(dep.project.artifact_registry_path(),&import_error),import_error);
                for(const auto& [uuid,artifact]:registry.entries()) {
                    dep.artifact_dependencies.push_back(artifact);
                    assets::AssetRegistryEntry item;item.handle.uuid=uuid;item.type=artifact.type;item.relative_path=artifact.relative_path;
                    require(dep.artifact_registry.register_asset(item)==assets::AssetRegistrationResult::Added,"Boundary artifact registry");
                }
                for(int i=0;i<2;++i) {
                    auto object=scene.make_game_object_snapshot(GameObjectSnapshotKind::Model);
                    object.name="Imported Plane "+std::to_string(i);object.transform.position={spot_shadows?(i?3.f:-3.f):(i?1.5f:-1.5f),.5f,spot_shadows?-2.f:pbr?-3.f:0.f};
                    object.model->model_ref=imported.model->handle;add(object);
                }
            }
            if(pbr){populate_pbr_fixture(scene,dep);data.runtime_files.push_back({dep.project.project_root/"PBR-RESOURCE-LICENSE.txt","Licenses/PBR-RESOURCE-LICENSE.txt"});}
            if(spot_shadows) {
                // Owned procedural mask, not a user's source image/import.
                assets::TextureAsset checker;checker.handle=shadow_mask_texture;checker.name="Shadow Mask";
                checker.width=checker.height=4;checker.format=assets::PixelFormat::Rgba8Srgb;checker.color_space=assets::ColorSpace::Srgb;checker.usage=assets::TextureUsage::Color;
                for(int y=0;y<4;++y)for(int x=0;x<4;++x)for(int c=0;c<4;++c)checker.data.push_back(std::byte(c==3&&((x+y)%2)?0:255));
                checker.mip_levels={{4,4,1,0,0,0,64}};const fs::path texture_path="Textures/ShadowMask.texture";std::string error;
                require(assets::ModelArtifactWriter::write(checker,dep.project.artifact_root()/texture_path,&error),error);
                assets::PersistentArtifactRegistry registry;require(registry.load(dep.project.artifact_registry_path(),&error),error);
                registry.upsert({checker.handle.uuid,assets::AssetType::Texture,texture_path,{},{},{},assets::kTextureArtifactFormatVersion});
                require(registry.save(dep.project.artifact_registry_path(),&error),error);
                dep.artifact_registry.register_asset({checker.handle,assets::AssetType::Texture,texture_path});
                dep.artifact_dependencies.clear();for(const auto& [id,row]:registry.entries())dep.artifact_dependencies.push_back(row);
                auto card=[&](const char* name,float x,bool blend,bool opaque=false) {
                    MaterialAsset mat=neutral;mat.handle.uuid=generate_asset_uuid();mat.name=name;mat.double_sided=true;
                    mat.alpha_mode=opaque?assets::AlphaMode::Opaque:blend?assets::AlphaMode::Blend:assets::AlphaMode::Mask;mat.opacity=blend?.4f:1.f;
                    assets::MaterialTextureBinding binding;binding.semantic=assets::MaterialTextureSemantic::BaseColor;binding.texture_ref=checker.handle;mat.textures.push_back(binding);
                    const fs::path path=std::string(name)+".mat";require(MaterialAssetSerializer::save(mat,dep.project.assets_root/path),"Spot fixture material");
                    write(fs::path((dep.project.assets_root/path).wstring()+L".meta"),Json{{"version",1},{"assetType","Material"},{"uuid",mat.handle.uuid}}.dump(2));
                    dep.asset_registry.register_asset({mat.handle,assets::AssetType::Material,path});
                    auto object=scene.make_game_object_snapshot(GameObjectSnapshotKind::Primitive);object.name=name;object.primitive->type=PrimitiveMeshType::Quad;
                    object.primitive->material_ref=mat.handle;object.primitive->material=mat.material;object.transform.position={x,.6f,0};object.transform.scale={1.4f,1.4f,1.4f};add(object);
                };
                card("Mask Card",1.5f,false);card("Blend Card",-1.5f,true);
                if(local_shadows)card("Opaque Card",4.f,false,true);
                auto mirrored=cube;mirrored.id=GameObjectId::generate();mirrored.name="Mirrored Cube";mirrored.transform.position={-2,0,-1};mirrored.transform.scale={-1,1,1};add(mirrored);
                write(dep.project.project_root/"SHADOW-FIXTURE-LICENSE.txt","Generated checker and mathematical fixture geometry: project-owned test data, CC0-1.0. No third-party Unity/Infernux media. Engine code retains its own license.\n");
                data.runtime_files.push_back({dep.project.project_root/"SHADOW-FIXTURE-LICENSE.txt","Licenses/SHADOW-FIXTURE-LICENSE.txt"});
            }
            const fs::path scene_relative=pbr?"PbrSample.scene":"LocalLighting.scene";
            const auto scene_file=dep.project.assets_root/scene_relative;
            require(scene.save_to_file(scene_file),"Acceptance Scene save");
            if(pbr) {
                const auto original=scene.display_settings();auto comparison=original;comparison.environment.environment_uuid.clear();
                const auto fallback_scene=dep.project.assets_root/"PbrWithoutEnvironment.scene";
                require(scene.set_display_settings(comparison)&&scene.save_to_file(fallback_scene),"PBR no-environment comparison");
                write(fs::path(fallback_scene.wstring()+L".meta"),Json{{"version",1},{"assetType","Scene"},{"uuid",generate_asset_uuid()}}.dump(2));
                comparison=original;comparison.exposure_ev=1;
                const auto brighter_scene=dep.project.assets_root/"PbrExposurePlusOne.scene";
                require(scene.set_display_settings(comparison)&&scene.save_to_file(brighter_scene),"PBR exposure comparison");
                write(fs::path(brighter_scene.wstring()+L".meta"),Json{{"version",1},{"assetType","Scene"},{"uuid",generate_asset_uuid()}}.dump(2));
                require(scene.set_display_settings(original),"Restore PBR startup settings");
            }
            if(local_shadows){Scene empty;empty.create_empty_scene();require(empty.save_to_file(dep.project.assets_root/"Empty.scene"),"Acceptance empty Scene");
                write(fs::path((dep.project.assets_root/"Empty.scene").wstring()+L".meta"),Json{{"version",1},{"assetType","Scene"},{"uuid",generate_asset_uuid()}}.dump(2));}
            const auto uuid=generate_asset_uuid();
            write(fs::path(scene_file.wstring()+L".meta"),Json{{"version",1},{"assetType","Scene"},{"uuid",uuid}}.dump(2));
            assets::AssetRegistryEntry entry; entry.handle.uuid=uuid;entry.type=assets::AssetType::Scene;entry.relative_path=scene_relative;
            require(dep.asset_registry.register_asset(entry)==assets::AssetRegistrationResult::Added,"Acceptance registry");
            dep.settings.project_uuid=dep.project.project_uuid;dep.settings.product_name="SenTwin Local Lighting Acceptance";
            if(hdr_display)dep.settings.product_name="SenTwin HDR Display Acceptance";
            if(pbr)dep.settings.product_name="SenTwin PBR Acceptance";
            const auto build_scene=fs::path("Assets")/scene_relative;
            dep.settings.scenes={{uuid,build_scene,true}};dep.settings.startup_scene_uuid=uuid;
            write(dep.project.project_root/"ProjectSettings/BuildSettings.json",Json{{"format_version",1},{"project_uuid",dep.project.project_uuid},
                {"target","WindowsX64"},{"product_name",dep.settings.product_name},{"window",{{"width",1280},{"height",720}}},
                {"startup_scene_uuid",uuid},{"scenes",Json::array({{{"asset_uuid",uuid},{"relative_path",core::path_to_utf8(build_scene)},{"enabled",true}}})}}.dump(2));
            if (pbr) {
                // Build from a reopened, verified registry, as the editor does.
                // The in-memory fixture can mask orphaned artifacts until reopening.
                assets::PersistentArtifactRegistry reopened;
                std::string error;
                require(reopened.load(dep.project.artifact_registry_path(), &error), error);
                auto control = std::make_shared<assets::RegistryVerificationControl>();
                assets::RegistryVerificationReport verification;
                require(reopened.verify_index(dep.project, true, true, control, verification),
                    verification.issues.empty() ? "PBR registry verification failed" : verification.issues.front());
                require(reopened.save(dep.project.artifact_registry_path(), &error), error);

                dep.asset_registry = reopened.indexed_sources();
                dep.artifact_registry = reopened.indexed_artifacts();
                dep.artifact_dependencies.clear();
                for (const auto& [id, row] : reopened.entries()) {
                    dep.artifact_dependencies.push_back(row);
                }
            }
            data.project_generation=1;data.output_directory=root/"Player";
            data.editor_installation_root=workspace/"build/sentwin"/configuration;
            data.hub_installation_root=workspace/"build/sentwin/Hub"/configuration;
            const auto player=workspace/"build/sentwin/Player"/configuration;
            request.player_file_roots={player};
            for(const auto& file:fs::directory_iterator(player))if(file.is_regular_file() &&
                (file.path().extension()==".dll"||file.path().filename()=="SenTwinPlayer.exe"))
                request.player_files.push_back({file.path(),file.path().filename()});
            data.runtime_input_roots={player,workspace/"build/sentwin/managed-package"/configuration};
            if(pbr||spot_shadows)data.runtime_input_roots.push_back(dep.project.project_root); // explicit fixture-owned provenance file only
            for(const auto& file:fs::recursive_directory_iterator(player/"Data"))if(file.is_regular_file())
                data.runtime_files.push_back({file.path(),file.path().lexically_relative(player/"Data")});
            const auto managed=workspace/"build/sentwin/managed-package"/configuration/"Managed";
            for(const auto* name:{"SenTwin.ScriptCore.dll","SenTwin.ScriptHost.dll","SenTwin.ScriptHost.runtimeconfig.json"})
                data.runtime_files.push_back({managed/name,fs::path("Managed")/name});
            const fs::path dotnet=SENTWIN_LOCAL_LIGHT_DOTNET_ROOT;
            data.runtime_input_roots.push_back(dotnet); data.dotnet_runtime_version=SENTWIN_LOCAL_LIGHT_DOTNET_VERSION;
            request.runtime_directories.push_back({dotnet/"host/fxr"/data.dotnet_runtime_version,fs::path("DotNet/host/fxr")/data.dotnet_runtime_version});
            request.runtime_directories.push_back({dotnet/"shared/Microsoft.NETCore.App"/data.dotnet_runtime_version,fs::path("DotNet/shared/Microsoft.NETCore.App")/data.dotnet_runtime_version});
            for(const auto* name:{"dotnet.exe","LICENSE.txt","ThirdPartyNotices.txt"})if(fs::is_regular_file(dotnet/name))
                data.runtime_files.push_back({dotnet/name,fs::path("DotNet")/name});
            build::PlayerBuildService service;require(service.start(request),"Acceptance package start");
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::minutes(3);
            while(service.busy() && std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(10));
            require(!service.busy(),"Acceptance package timeout");
            auto result=service.try_take_result(dep.project.project_uuid,1);
            if(result)for(const auto& issue:result->preflight.errors)std::cerr<<issue.message<<'\n';
            require(result && result->success(),result?result->message+" Path="+core::path_to_utf8(result->error_path):"No acceptance result");
            player::PlayerRuntimeContext context;
            auto status=player::resolve_player_runtime_context(data.output_directory/"SenTwinPlayer.exe",{},context);
            require(status.success(),status.message);
            player::PlayerSceneSession session; status=session.load(context,root/"session-user");require(status.success(),status.message);
            require(session.render_scene().extract_render_data().local_lights.size()==2,"Published Scene must retain both lights");
            if(local_shadows||pbr){const auto& lights=session.render_scene().extract_render_data().local_lights;
                require(std::all_of(lights.begin(),lights.end(),[](const auto& l){return l.light.shadow.cast_shadows;}),"Published local shadow authoring flags");}
            if(hdr_display)require(session.render_scene().display_settings()==scene.display_settings(),"Published HDR display settings mismatch");
            if(pbr){
                bool normal=false,ao=false;
                for(const auto& object:session.render_scene().game_objects())
                    if(const auto* mesh=object->component<MeshRendererComponent>();mesh && mesh->material_ref().asset){
                        const auto& m=*mesh->material_ref().asset;
                        normal|=m.name=="Normal Strength 2"&&m.normal_scale==2;
                        ao|=m.name=="AO Strength 0"&&m.occlusion_strength==0;
                    }
                require(normal&&ao,"Published v4 material strengths must reach runtime components");
            }
            const auto* loaded_floor=session.render_scene().game_object(floor.id)->component<MeshRendererComponent>();
            require(loaded_floor && loaded_floor->material_ref().handle==neutral.handle &&
                loaded_floor->material_ref().asset && loaded_floor->material_ref().asset->material.base_color==neutral.material.base_color &&
                loaded_floor->material().base_color==neutral.material.base_color,"Published shared material must retain neutral values");
            session.shutdown();
            if(pbr) {
                // Isolated fixture only: package load must work without author
                // Assets or Library, then restore both for the manual lab.
                struct OfflineSources {fs::path root;~OfflineSources(){std::error_code ec;for(const char* name:{"Assets","Library"}) {
                    const auto offline=root/(std::string(name)+".offline");if(fs::exists(offline))fs::rename(offline,root/name,ec);}}} restore{dep.project.project_root};
                fs::rename(dep.project.assets_root,dep.project.project_root/"Assets.offline");
                fs::rename(dep.project.library_root,dep.project.project_root/"Library.offline");
                player::PlayerSceneSession detached;status=detached.load(context,root/"detached-user");require(status.success(),status.message);
                const auto& environment=detached.render_scene().display_settings().environment;
                require(!environment.environment_uuid.empty(),"Packaged IBL configuration missing");
                const auto* row=detached.render_scene().asset_manager().artifact_registry().find_by_uuid(environment.environment_uuid);
                require(row && row->type==assets::AssetType::Environment,"Packaged environment root missing");
                assets::EnvironmentAsset asset;std::string error;
                require(assets::ModelArtifactReader::read(detached.render_scene().asset_manager().project_context().artifact_root()/row->relative_path,asset,&error),error);
                for(const auto& ref:asset.dependencies()){const auto* t=detached.render_scene().asset_manager().artifact_registry().find_by_uuid(ref.uuid);
                    require(t && fs::is_regular_file(detached.render_scene().asset_manager().project_context().artifact_root()/t->relative_path),"Packaged environment texture missing");}
                detached.shutdown();
            }
            Log::shutdown();
            std::cout<<(pbr?"PBR_PACKAGE ":hdr_display?"HDR_DISPLAY_PACKAGE ":model_boundary?"MODEL_GPU_BOUNDARY_PACKAGE ":"LOCAL_LIGHT_PACKAGE ")<<core::path_to_utf8(data.output_directory)<<'\n';return 0;
        }catch(const std::exception& error){std::cerr<<error.what()<<'\n';Log::shutdown();return 1;}
    }
    // Acceptance-only adapter over the existing production build service.
    // No fake native files; explicit independent project + installed runtime.
    if (argc == 6 && std::wstring_view(argv[1]) == L"--industrial") {
        try {
            const fs::path project_file = fs::absolute(argv[2]), installation = fs::absolute(argv[3]);
            core::ProjectDescriptor descriptor; std::string error;
            require(core::ProjectDescriptorSerializer::load(project_file, descriptor, &error), error);
            build::PlayerBuildRequest request;
            request.build_generation = 1;
            auto& data = request.data; auto& dep = data.dependency_request;
            dep.project = core::ProjectContext::legacy_development(project_file.parent_path(), descriptor.project_name, descriptor.project_uuid);
            dep.project.project_file = project_file;
            const fs::path scene_relative = argv[5];
            std::ifstream meta_stream(fs::path((dep.project.project_root / scene_relative).wstring() + L".meta"));
            Json scene_meta; meta_stream >> scene_meta;
            const auto scene_uuid = scene_meta.at("uuid").get<std::string>();
            assets::AssetRegistryEntry scene;
            scene.handle.uuid = scene_uuid; scene.type = assets::AssetType::Scene;
            scene.relative_path = (dep.project.project_root / scene_relative).lexically_relative(dep.project.assets_root);
            require(dep.asset_registry.register_asset(scene) == assets::AssetRegistrationResult::Added, "Scene registration failed");
            assets::PersistentArtifactRegistry registry;
            require(registry.load(dep.project.artifact_registry_path(), &error), error);
            for (const auto& [uuid, value] : registry.entries()) {
                dep.artifact_dependencies.push_back(value);
                assets::AssetRegistryEntry entry;
                entry.handle.uuid = uuid; entry.type = value.type; entry.relative_path = value.relative_path;
                require(dep.artifact_registry.register_asset(entry) == assets::AssetRegistrationResult::Added, "Artifact registration failed");
            }
            dep.settings.project_uuid = dep.project.project_uuid;
            dep.settings.product_name = "Industrial sx1 Acceptance";
            dep.settings.scenes = {{scene_uuid, scene_relative, true}};
            dep.settings.startup_scene_uuid = scene_uuid;
            data.output_directory = fs::absolute(argv[4]);
            data.editor_installation_root = installation;
            data.hub_installation_root = installation.parent_path() / "Hub";
            data.project_generation = 1;
            const auto player = installation / "Player";
            request.player_file_roots.push_back(player);
            for (const auto& file : fs::directory_iterator(player))
                if (file.is_regular_file() && (file.path().extension() == ".dll" || file.path().filename() == "SenTwinPlayer.exe"))
                    request.player_files.push_back({file.path(), file.path().filename()});
            for (const auto& file : fs::recursive_directory_iterator(player / "Data"))
                if (file.is_regular_file())
                    data.runtime_files.push_back({file.path(), file.path().lexically_relative(player / "Data")});
            for (const auto* name : {"SenTwin.ScriptCore.dll", "SenTwin.ScriptHost.dll", "SenTwin.ScriptHost.runtimeconfig.json"})
                data.runtime_files.push_back({installation / "Managed" / name, fs::path("Managed") / name});
            const auto dotnet = installation / "Runtime/dotnet";
            data.runtime_input_roots = {player, installation / "Managed", dotnet};
            data.dotnet_runtime_version = core::path_to_utf8(fs::directory_iterator(dotnet / "host/fxr")->path().filename());
            request.runtime_directories.push_back({dotnet, "DotNet"});
            build::PlayerBuildService service;
            require(service.start(request), "Industrial build start failed");
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);
            while (service.busy() && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            require(!service.busy(), "Industrial build timed out");
            auto result = service.try_take_result(dep.project.project_uuid, request.build_generation);
            if (result && !result->success()) {
                for (const auto& issue : result->preflight.errors) std::cerr << issue.message << '\n';
            }
            require(result && result->success(), result ? result->message : "No build result");
            std::cout << "INDUSTRIAL_PACKAGE " << core::path_to_utf8(result->output_directory) << '\n';
            return 0;
        } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
    }
    const auto root = fs::temp_directory_path() / core::path_from_utf8("SenTwin 构建服务 " + generate_asset_uuid());
    int checks = 0;
    try {
        build::PlayerBuildRequest request;
        auto& data = request.data; auto& dep = data.dependency_request;
        request.build_generation = 7; data.project_generation = 2;
        dep.project = core::ProjectContext::legacy_development(root / "Project", "Build Test", generate_asset_uuid());
        require(dep.project.ensure_writable_directories(), "Project setup");
        core::ProjectDescriptor descriptor;
        descriptor.project_name = dep.project.project_name; descriptor.project_uuid = dep.project.project_uuid;
        descriptor.engine_version = sentwin::build::EngineVersion;
        require(core::ProjectDescriptorSerializer::save(dep.project.project_file, descriptor), "Project descriptor");
        dep.settings.project_uuid = dep.project.project_uuid; dep.settings.product_name = "中文构建测试";
        dep.settings.scenes = {{"startup", "Assets/Main.nscene", true}}; dep.settings.startup_scene_uuid = "startup";
        const Json document{{"version", 5}, {"game_objects", Json::array({{
            {"id", "cube"}, {"parent_id", ""}, {"name", "Cube"}, {"active", true}, {"components", Json::array({
                {{"type", "Transform"}, {"position", {0,0,0}}, {"rotation", {0,0,0}}, {"scale", {1,1,1}}},
                {{"type", "MeshRenderer"}, {"mesh_ref", {{"uuid", "mesh:primitive:cube"}}}, {"material_ref", {{"uuid", "material:default"}}}}
            })}}})}};
        const auto scene = dep.project.assets_root / "Main.nscene";
        write(scene, document.dump(2));
        write(fs::path(scene.wstring() + L".meta"), Json{{"version", 1}, {"assetType", "Scene"}, {"uuid", "startup"}}.dump());
        assets::AssetRegistryEntry entry; entry.handle.uuid = "startup"; entry.type = assets::AssetType::Scene; entry.relative_path = "Main.nscene";
        require(dep.asset_registry.register_asset(entry) == assets::AssetRegistrationResult::Added, "Scene registration");
        data.editor_installation_root = root / "Editor"; data.hub_installation_root = root / "Hub";
        std::string spirv(20, '\0'); spirv[0] = 3; spirv[1] = 2; spirv[2] = 0x23; spirv[3] = 7;
        for (const auto* name : {"mesh.vert.spv", "mesh.frag.spv", "mesh_point_shadow.frag.spv",
                "procedural_sky.vert.spv", "procedural_sky.frag.spv",
                "grid.vert.spv", "grid.frag.spv",
                "runtime_ui_rect.vert.spv", "runtime_ui_rect.frag.spv",
                "runtime_ui_world.vert.spv",
                "runtime_ui_text.vert.spv", "runtime_ui_text.frag.spv",
                "runtime_ui_texture.vert.spv", "runtime_ui_texture.frag.spv",
                "shadow_depth.vert.spv", "spot_shadow_depth.vert.spv", "spot_shadow_depth.frag.spv", "hiz_build.comp.spv", "occlusion_cull.comp.spv",
                "player_present.vert.spv", "player_present.frag.spv", "view_display.frag.spv"}) {
            const auto source = data.editor_installation_root / "Shaders" / name; write(source, spirv);
            data.runtime_files.push_back({source, fs::path("Shaders") / name});
        }
        const auto font = data.editor_installation_root / "Fonts/Inter-Regular.otf";
        write(font, "font-fixture"); data.runtime_files.push_back({font, "Fonts/Inter-Regular.otf"});
        // Native file fixtures validate orchestration/layout, not executable/driver behavior.
        for (const auto* name : {"SenTwinPlayer.exe", "glfw3.dll", "vulkan-1.dll", "spdlogd.dll", "spdlog.dll", "fmtd.dll", "fmt.dll", "nethost.dll"}) {
            const auto source = data.editor_installation_root / name; write(source, "native-fixture");
            request.player_files.push_back({source, name});
        }
        const auto runtime_directory = data.editor_installation_root / "RuntimeFixtures";
        write(runtime_directory / "nested" / "example.dat", "runtime-fixture");
        request.runtime_directories.push_back({runtime_directory, "Builtins"});
        const auto player_template = root / "InstalledPlayer";
        write(player_template / "optional.dll", "trusted-player-fixture");
        write(player_template / "Data/Shaders/mesh.vert.spv", spirv);
        data.runtime_files.front().source = player_template / "Data/Shaders/mesh.vert.spv";
        data.runtime_input_roots.push_back(player_template);
        request.player_file_roots.push_back(player_template);
        request.player_files.push_back({player_template / "optional.dll", "optional.dll"});
        data.output_directory = root / "Output";
        build::PlayerBuildService service;
        require(service.start(request) && !service.start(request), "Reject duplicate start"); ++checks;
        wait(service);
        if (service.progress().stage != Stage::AwaitingPublication) {
            auto failure = take(service, request);
            throw std::runtime_error("No publication before identity gate: " + failure.message);
        }
        require(service.progress().stage == Stage::AwaitingPublication && !fs::exists(data.output_directory), "No publication before identity gate"); ++checks;
        auto result = take(service, request);
        require(result.success() && fs::is_regular_file(data.output_directory / "SenTwinPlayer.exe") &&
            fs::is_regular_file(data.output_directory / "PlayerManifest.json") && fs::is_directory(data.output_directory / "Data") &&
            fs::is_regular_file(data.output_directory / "Data/Builtins/nested/example.dat") &&
            fs::is_regular_file(data.output_directory / "optional.dll"), "Publish failed: " + result.message); ++checks;
        require(result.project_uuid == dep.project.project_uuid && result.build_generation == request.build_generation && clean(root), "Identity/cleanup"); ++checks;
        // A complete formal service publication with two enabled Scenes and a
        // disabled authoring Scene. Keep the original single-Scene fixture above.
        auto multiple = request;
        auto& multi_dep = multiple.data.dependency_request;
        multiple.data.output_directory = root / "MultipleScenes";
        multi_dep.settings.scenes.push_back({"scene-b", "Assets/B.scene", true});
        multi_dep.settings.scenes.push_back({"disabled-scene", "Assets/Disabled.scene", false});
        multi_dep.settings.startup_scene_uuid = "scene-b";
        auto b_document = document;
        auto unique_object = document["game_objects"][0]; unique_object["id"] = "b-only";
        unique_object["components"][1]["material_ref"]["uuid"] = "b-material";
        b_document["game_objects"].push_back(unique_object);
        write(dep.project.assets_root / "B.scene", b_document.dump(2));
        write(dep.project.assets_root / "B.scene.meta", Json{{"version",1},{"assetType","Scene"},{"uuid","scene-b"}}.dump());
        multi_dep.asset_registry.register_asset({AssetHandle{"scene-b"}, assets::AssetType::Scene, "B.scene"});
        ::MaterialAsset b_material; b_material.handle.uuid = "b-material"; b_material.name = "B only";
        assets::MaterialTextureBinding b_binding; b_binding.texture_ref.uuid = "b-texture";
        b_material.textures.push_back(b_binding);
        require(MaterialAssetSerializer::save(b_material, dep.project.assets_root / "B.mat"), "B material fixture");
        multi_dep.asset_registry.register_asset({b_material.handle, assets::AssetType::Material, "B.mat"});
        assets::TextureAsset b_texture; b_texture.handle.uuid = "b-texture"; b_texture.name = "B only";
        b_texture.width = b_texture.height = 1; b_texture.format = assets::PixelFormat::Rgba8Unorm;
        b_texture.mip_levels = {{1,1,1,0,0,0,4}}; b_texture.data.assign(4, std::byte{255});
        std::string texture_error;
        require(assets::ModelArtifactWriter::write(b_texture, dep.project.artifact_root() / "B.texture", &texture_error), texture_error);
        multi_dep.artifact_registry.register_asset({b_texture.handle, assets::AssetType::Texture, "B.texture"});
        auto multiple_result = run(multiple);
        require(multiple_result.success(), "Two-Scene service publication failed: " + multiple_result.message); ++checks;
        const auto detached_output = root / "DetachedScenes";
        fs::rename(multiple.data.output_directory, detached_output);
        const auto hidden_authoring = root / "HiddenProject";
        fs::rename(dep.project.project_root, hidden_authoring);
        player::PlayerRuntimeContext detached;
        require(player::resolve_player_runtime_context(detached_output / "SenTwinPlayer.exe", {}, detached).success() &&
            detached.startup_scene_uuid == "scene-b" && detached.packaged_manifest->scenes.size() == 2,
            "Detached formal package must resolve existing startup UUID and both Scenes");
        for (const auto* uuid : {"startup", "scene-b"}) {
            fs::path path;
            require(player::resolve_player_scene_path(detached, uuid, path).success() && fs::is_regular_file(path),
                "Detached formal package Scene UUID resolution");
        }
        fs::path rejected_path;
        require(player::resolve_player_scene_path(detached, "disabled-scene", rejected_path).status == player::PlayerStartupStatus::SceneUnavailable,
            "Disabled Scene became a runtime entry");
        Log::init(root / "DetachedUser/Logs", "SenTwinScenePublicationTests", false);
        { player::PlayerSceneSession startup_b;
            const auto loaded = startup_b.load(detached, root / "DetachedUser");
            require(loaded.success() && startup_b.object_count() == 2, "Detached B startup: " + loaded.message);
        }
        Log::shutdown();
        fs::rename(hidden_authoring, dep.project.project_root); ++checks;
        auto invalid_multi = multiple;
        invalid_multi.data.output_directory = root / "MissingBDependency";
        invalid_multi.data.dependency_request.artifact_registry.remove_uuid("b-texture");
        const auto missing_b_result = run(invalid_multi);
        require(!missing_b_result.success() && !fs::exists(invalid_multi.data.output_directory) && clean(root) &&
            missing_b_result.message.find("b-texture") != std::string::npos,
            "Missing B dependency must fail clearly without publication: " + missing_b_result.message); ++checks;
        invalid_multi = multiple; invalid_multi.data.output_directory = root / "DisabledStartup";
        invalid_multi.data.dependency_request.settings.startup_scene_uuid = "disabled-scene";
        require(run(invalid_multi).status == Status::PreflightFailed && !fs::exists(invalid_multi.data.output_directory),
            "Disabled startup must block publication"); ++checks;
        invalid_multi = multiple; invalid_multi.data.output_directory = root / "DuplicateScene";
        invalid_multi.data.dependency_request.settings.scenes.push_back(multi_dep.settings.scenes[1]);
        require(run(invalid_multi).status == Status::PreflightFailed && !fs::exists(invalid_multi.data.output_directory) && clean(root),
            "Duplicate Scene UUID must block publication"); ++checks;
        auto changed = request;
        require(run(changed).status == Status::TargetExists && fs::exists(data.output_directory / "SenTwinPlayer.exe"), "Preserve successful output"); ++checks;
        changed.data.output_directory = root / "EmptyExisting"; fs::create_directory(changed.data.output_directory);
        require(run(changed).status == Status::TargetExists && fs::is_empty(changed.data.output_directory), "Existing empty directory also refused"); ++checks;
        changed.data.output_directory = root / "Cancelled";
        require(service.start(changed), "Cancel start"); service.cancel(); service.cancel();
        require(take(service, changed).status == Status::Cancelled && !fs::exists(changed.data.output_directory) && clean(root), "Repeated cancellation"); ++checks;
        changed.data.output_directory = root / "CancelledReady";
        require(service.start(changed), "Ready cancel start"); wait(service); service.cancel();
        require(take(service, changed).status == Status::Cancelled && clean(root), "Cancel prepared package"); ++checks;
        changed.data.output_directory = root / "Expired";
        require(service.start(changed), "Expired start"); wait(service);
        result = *service.try_take_result("project-b", changed.build_generation);
        require(result.status == Status::AsyncResultExpired && !fs::exists(changed.data.output_directory) && clean(root), "Project B cannot publish A"); ++checks;
        changed.data.output_directory = root / "ExpiredGeneration";
        require(service.start(changed), "Generation start"); wait(service);
        result = *service.try_take_result(dep.project.project_uuid, changed.build_generation + 1);
        require(result.status == Status::AsyncResultExpired && clean(root), "Expired generation"); ++checks;
        changed.data.output_directory = root / "ExpiredInFlight";
        require(service.start(changed), "In-flight generation start");
        auto expired = service.try_take_result("project-b", changed.build_generation);
        if (!expired) { wait(service); expired = service.try_take_result("project-b", changed.build_generation); }
        require(expired && expired->status == Status::AsyncResultExpired && clean(root) &&
            !fs::exists(changed.data.output_directory), "Project switch cancels in-flight build"); ++checks;
        changed.data.output_directory = root / "RacedTarget";
        require(service.start(changed), "Race start"); wait(service);
        write(changed.data.output_directory / "keep.txt", "user-owned");
        require(take(service, changed).status == Status::TargetExists && fs::file_size(changed.data.output_directory / "keep.txt") == 10 && clean(root), "Raced target not overwritten"); ++checks;
        write(root / "ParentFile", "not-a-directory"); changed.data.output_directory = root / "ParentFile/Output";
        require(run(changed).status == Status::IoError && fs::file_size(root / "ParentFile") == 15, "Unwritable output path safe failure"); ++checks;
        changed = request; changed.data.output_directory = root / "WriteFailure";
        changed.player_files.push_back({request.player_files.front().source, fs::path(std::wstring(500, L'x') + L".dll")});
        const auto write_failure = run(changed);
        require(write_failure.status == Status::IoError && !write_failure.error_path.empty() &&
            !fs::exists(changed.data.output_directory) && clean(root), "Filesystem write target failure must clean staging: " + write_failure.message); ++checks;
        changed = request; changed.data.output_directory = dep.project.assets_root / "UnsafeBuild";
        require(run(changed).status == Status::PreflightFailed && !fs::exists(changed.data.output_directory), "Protected Assets rejected before writes"); ++checks;
        write(scene, "{broken"); changed.data.output_directory = root / "CorruptScene";
        require(run(changed).status == Status::PreflightFailed && clean(root), "Corrupt Scene safe failure"); ++checks;
        write(scene, document.dump(2));
        changed = request; changed.data.output_directory = root / "MissingNative";
        std::erase_if(changed.player_files, [](const auto& file) { return file.package_relative_path == "nethost.dll"; });
        require(run(changed).status == Status::ValidationFailed && !fs::exists(changed.data.output_directory) && clean(root), "Missing required file blocks publication"); ++checks;
        changed = request; changed.data.output_directory = root / "CorruptShader";
        write(data.runtime_files[0].source, "not-spirv");
        require(run(changed).status == Status::ValidationFailed && clean(root), "Corrupt shader blocks publication"); ++checks;
        write(data.runtime_files[0].source, spirv);
        changed = request; changed.data.output_directory = root / "CorruptArtifact";
        auto referenced = document;
        referenced["game_objects"][0]["components"].push_back({{"type", "UIRect"}});
        referenced["game_objects"][0]["components"].push_back({{"type", "UIImage"}, {"texture_uuid", "broken-texture"}});
        write(scene, referenced.dump(2));
        const auto broken_artifact = dep.project.artifact_root() / "broken.ntexture";
        write(broken_artifact, "corrupt-artifact");
        entry.handle.uuid = "broken-texture"; entry.type = assets::AssetType::Texture; entry.relative_path = "broken.ntexture";
        require(changed.data.dependency_request.artifact_registry.register_asset(entry) == assets::AssetRegistrationResult::Added, "Artifact registry");
        const auto corruption = run(changed);
        require(corruption.status == Status::DependencyFailed && corruption.error_path == broken_artifact &&
            clean(root) && !fs::exists(changed.data.output_directory), "Corrupt Artifact diagnostics: " + corruption.message); ++checks;
        write(scene, document.dump(2));
        changed = request; changed.data.output_directory = root / "ScriptFailure"; changed.data.scripts.latest_failed = true;
        require(run(changed).status == Status::PreflightFailed && clean(root), "Compile failure blocks build"); ++checks;
        changed = request; changed.data.output_directory = root / "Reuse";
        require(service.start(changed) && take(service, changed).success(), "Service reused after failure/cancel"); ++checks;
        // Optional retained sample built from the REAL development Player installation.
        if (argc == 3 || argc == 5) {
            changed = request; changed.data.output_directory = fs::path(argv[1]);
            changed.data.editor_installation_root = fs::path(argv[2]);
            changed.runtime_directories.clear();
            changed.player_files.clear(); changed.data.runtime_files.clear();
            for (const auto* name : {"SenTwinPlayer.exe", "glfw3.dll", "vulkan-1.dll",
                    "spdlogd.dll", "spdlog.dll", "fmtd.dll", "fmt.dll", "nethost.dll"}) {
                const auto source = changed.data.editor_installation_root / name;
                if (fs::is_regular_file(source)) changed.player_files.push_back({source, name});
            }
            for (const auto* name : {"mesh.vert.spv", "mesh.frag.spv", "mesh_point_shadow.frag.spv",
                    "procedural_sky.vert.spv", "procedural_sky.frag.spv",
                    "grid.vert.spv", "grid.frag.spv",
                    "runtime_ui_rect.vert.spv", "runtime_ui_rect.frag.spv",
                    "runtime_ui_world.vert.spv",
                    "runtime_ui_text.vert.spv", "runtime_ui_text.frag.spv",
                    "runtime_ui_texture.vert.spv", "runtime_ui_texture.frag.spv",
                    "shadow_depth.vert.spv", "spot_shadow_depth.vert.spv", "spot_shadow_depth.frag.spv", "hiz_build.comp.spv", "occlusion_cull.comp.spv",
                    "player_present.vert.spv", "player_present.frag.spv", "view_display.frag.spv"})
                changed.data.runtime_files.push_back({changed.data.editor_installation_root / "Data/Shaders" / name,
                    fs::path("Shaders") / name});
            changed.data.runtime_files.push_back({changed.data.editor_installation_root / "Data/Fonts/Inter-Regular.otf", "Fonts/Inter-Regular.otf"});
            for (const auto& item : fs::directory_iterator(changed.data.editor_installation_root / "Data/Licenses"))
                if (item.is_regular_file()) changed.data.runtime_files.push_back({item.path(), fs::path("Licenses") / item.path().filename()});
            if (argc == 5) {
                const fs::path managed = argv[3], dotnet = argv[4];
                changed.data.runtime_input_roots.push_back(managed);
                changed.data.runtime_input_roots.push_back(dotnet);
                for (const auto* name : {"SenTwin.ScriptCore.dll", "SenTwin.ScriptHost.dll", "SenTwin.ScriptHost.runtimeconfig.json"})
                    changed.data.runtime_files.push_back({managed / name, fs::path("Managed") / name});
                const auto fxr = dotnet / "host/fxr";
                auto version = fs::directory_iterator(fxr)->path().filename();
                changed.data.dotnet_runtime_version = core::path_to_utf8(version);
                changed.runtime_directories.push_back({fxr / version, fs::path("DotNet/host/fxr") / version});
                changed.runtime_directories.push_back({dotnet / "shared/Microsoft.NETCore.App" / version,
                    fs::path("DotNet/shared/Microsoft.NETCore.App") / version});
            }
            const auto sample = run(changed); require(sample.success(), "Real sample: " + sample.message);
            std::wcout << L"Retained output: " << sample.output_directory.wstring() << L'\n';
        }
        fs::remove_all(root); // Unique, exclusively test-owned fixture.
        std::cout << "PlayerBuildService: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "PlayerBuildService failed after " << checks << " checks: " << e.what() << '\n';
        std::error_code ec; fs::remove_all(root, ec); return 1;
    }
}
