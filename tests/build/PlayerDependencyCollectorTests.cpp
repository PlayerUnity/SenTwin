#include "build/PlayerDependencyCollector.h"
#include "assets/artifact/ModelArtifact.h"
#include "assets/artifact/ModelContainerArtifact.h"
#include "assets/prefab/PrefabAssetSerializer.h"
#include "assets/input/InputActionAssetSerializer.h"
#include "assets/AssetUuid.h"
#include "assets/MaterialAssetSerializer.h"
#include "core/Utf8Path.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace sentwin;
using assets::AssetType;
using Code = build::DependencyCode;
using Json = nlohmann::json;
void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}
void write(const std::filesystem::path& path, const Json& value) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary); stream << value.dump();
    require(static_cast<bool>(stream), "Fixture write failed");
}
void entry(assets::AssetRegistry& registry, std::string id, AssetType type, std::filesystem::path path) {
    assets::AssetRegistryEntry e; e.handle.uuid = std::move(id); e.type = type; e.relative_path = std::move(path);
    require(registry.register_asset(e) == assets::AssetRegistrationResult::Added, "Registry fixture failed");
}
bool has(const build::PlayerDependencyReport& report, Code code) {
    for (const auto& d : report.diagnostics) if (d.code == code) return true;
    return false;
}
std::size_t count(const build::PlayerDependencyReport& report, AssetType type) {
    const auto it = report.by_type.find(type); return it == report.by_type.end() ? 0 : it->second.size();
}
Json scene_document() {
    return {{"version", 5}, {"game_objects", Json::array({
        {{"id", "object"}, {"name", "中文 Cube"}, {"parent_id", ""},
         {"components", Json::array({{{"type", "Model"}, {"model_ref", {{"uuid", "model"}}}},
             {{"type", "UIImage"}, {"texture_uuid", "texture"}}})},
         {"prefab_instance", {{"asset_uuid", "prefab-a"}}}}})}};
}
void prefab(const std::filesystem::path& path, const std::string& uuid, const std::string& ref) {
    scene::PrefabData data; data.asset_uuid.uuid = uuid; data.root_node_id.value = "prefab-node";
    scene::PrefabNodeData node; node.id = data.root_node_id; node.name = "中文 Prefab";
    node.components.emplace_back(scene::TransformSnapshot{});
    scene::BehaviorSnapshot behavior; behavior.behavior_type_id.value = "missing-but-persistent";
    behavior.serialized_properties.push_back({"asset", scene::BehaviorAssetUuid{ref}});
    node.components.emplace_back(behavior); data.nodes.push_back(node);
    std::string error;
    require(assets::PrefabAssetSerializer::save(data, path, &error), "Prefab fixture: " + error);
}
build::PlayerDependencyReport collect(const build::PlayerDependencyRequest& request) {
    return build::PlayerDependencyCollector::collect(request);
}
}
int main() {
    using namespace sentwin;
    const auto root = std::filesystem::temp_directory_path() / core::path_from_utf8("SenTwin 依赖 " + generate_asset_uuid());
    int checks = 0;
    try {
        build::PlayerDependencyRequest request;
        request.project = core::ProjectContext::legacy_development(root, "依赖测试", "project-a");
        require(request.project.ensure_writable_directories(), "Project fixture");
        request.settings.project_uuid = "project-a";
        request.settings.scenes = {{"scene-b", "Assets/wrong-name.scene", true}, {"scene-a", "Assets/ignored.scene", true}, {"disabled", {}, false}};
        request.settings.startup_scene_uuid = "scene-a";
        for (const auto* id : {"scene-a", "scene-b"}) {
            const auto path = core::path_from_utf8(std::string("场景/") + id + ".scene");
            entry(request.asset_registry, id, AssetType::Scene, path);
            write(request.project.assets_root / path, scene_document());
        }
        entry(request.asset_registry, "prefab-a", AssetType::Prefab, "Prefabs/A.prefab");
        entry(request.asset_registry, "prefab-b", AssetType::Prefab, "Prefabs/B.prefab");
        prefab(request.project.assets_root / "Prefabs/A.prefab", "prefab-a", "prefab-b");
        prefab(request.project.assets_root / "Prefabs/B.prefab", "prefab-b", "material");
        assets::TextureAsset texture; texture.handle.uuid = "texture"; texture.name = "Texture";
        texture.width = texture.height = 1; texture.format = assets::PixelFormat::Rgba8Unorm;
        texture.mip_levels = {{1,1,1,0,0,0,4}}; texture.data.assign(4, std::byte{255});
        std::string error;
        const auto artifact_root = request.project.artifact_root();
        require(assets::ModelArtifactWriter::write(texture, artifact_root / "renamed/texture.texture", &error), error);
        entry(request.artifact_registry, "texture", AssetType::Texture, "renamed/texture.texture");
        assets::MaterialAsset material; material.handle.uuid = "material"; material.name = "Material";
        material.textures.push_back({assets::MaterialTextureSemantic::BaseColor, AssetHandle{"texture"}});
        require(assets::ModelArtifactWriter::write(material, artifact_root / "renamed/material.material", &error), error);
        entry(request.artifact_registry, "material", AssetType::Material, "renamed/material.material");
        assets::MeshAsset mesh; mesh.handle.uuid = "mesh"; mesh.name = "Triangle";
        mesh.geometry.vertices.positions = {{0,0,0},{1,0,0},{0,1,0}};
        mesh.geometry.vertices.normals = {{0,0,1},{0,0,1},{0,0,1}};
        mesh.geometry.vertices.tangents = {{1,0,0,1},{1,0,0,1},{1,0,0,1}};
        mesh.geometry.vertices.texcoord0 = {{0,0},{1,0},{0,1}};
        mesh.geometry.indices = {0,1,2}; mesh.recalculate_bounds();
        mesh.submeshes = {{0,3,0,material.handle,mesh.bounds}};
        require(assets::ModelArtifactWriter::write(mesh, artifact_root / "geometry.mesh", &error), error);
        entry(request.artifact_registry, "mesh", AssetType::Mesh, "geometry.mesh");
        assets::ModelAsset model; model.handle.uuid = "model"; model.name = "Model";
        model.root_node = 0; model.mesh_refs = {mesh.handle}; model.material_refs = {material.handle};
        assets::ModelNode node; node.name = "Root"; node.mesh_refs = {mesh.handle};
        node.local_bounds = node.hierarchy_bounds = mesh.bounds; model.nodes = {node}; model.bounds = mesh.bounds;
        require(assets::ModelArtifactWriter::write(model, artifact_root / "renamed/model.model", &error), error);
        entry(request.artifact_registry, "model", AssetType::Model, "renamed/model.model");
        request.artifact_dependencies = {{"model", AssetType::Model, "renamed/model.model", {}, {}, {"mesh","material"}, 1},
            {"mesh", AssetType::Mesh, "geometry.mesh", {}, {}, {"material"}, assets::kMeshArtifactFormatVersion}};
        // Unreferenced FBX, bad Scene, cache and unrelated artifact never become roots.
        write(request.project.assets_root / "unused.fbx", Json{{"unused", true}});
        entry(request.asset_registry, "unused-scene", AssetType::Scene, "unused.scene");
        write(request.project.library_root / "PreviewCache/not-a-runtime-resource.json", Json{});
        auto report = collect(request);
        for (const auto& d : report.diagnostics) std::cerr << d.asset_uuid << ": " << d.message << '\n';
        require(report.complete() && count(report, AssetType::Scene) == 2 && count(report, AssetType::Prefab) == 2 &&
            count(report, AssetType::Model) == 1 && count(report, AssetType::Mesh) == 1 &&
            count(report, AssetType::Material) == 1 && count(report, AssetType::Texture) == 1,
            "Shared Model/Material/Texture + recursive Prefab graph must be complete/deduplicated"); ++checks;
        require(report.enabled_scene_uuids == std::vector<std::string>{"scene-b", "scene-a"} &&
            report.by_type.at(AssetType::Scene)[0].asset_uuid == "scene-a" && !std::filesystem::exists(root / "Output"),
            "Stable order / UUID resolution / no copying"); ++checks;
        auto again = collect(request);
        require(again.by_type.at(AssetType::Model)[0].dependencies == report.by_type.at(AssetType::Model)[0].dependencies,
            "Repeated collection stability"); ++checks;
        // A/B share the original Model/Prefab/Material/Texture closure; B alone
        // adds a Prefab -> authored Material -> Texture closure.
        auto b_texture = texture; b_texture.handle.uuid = "b-only-texture";
        require(assets::ModelArtifactWriter::write(b_texture, artifact_root / "B.texture", &error), error);
        entry(request.artifact_registry, b_texture.handle.uuid, AssetType::Texture, "B.texture");
        ::MaterialAsset b_material; b_material.handle.uuid = "b-only-material"; b_material.name = "B only";
        assets::MaterialTextureBinding b_binding; b_binding.texture_ref = b_texture.handle;
        b_material.textures.push_back(b_binding);
        require(MaterialAssetSerializer::save(b_material, request.project.assets_root / "B.mat", &error), error);
        entry(request.asset_registry, b_material.handle.uuid, AssetType::Material, "B.mat");
        prefab(request.project.assets_root / "Prefabs/OnlyB.prefab", "b-only-prefab", b_material.handle.uuid);
        entry(request.asset_registry, "b-only-prefab", AssetType::Prefab, "Prefabs/OnlyB.prefab");
        auto b_scene = scene_document();
        auto b_object = b_scene["game_objects"][0]; b_object["id"] = "b-object";
        b_object["prefab_instance"]["asset_uuid"] = "b-only-prefab";
        b_scene["game_objects"].push_back(b_object);
        const auto b_scene_file = request.project.assets_root / core::path_from_utf8("场景/scene-b.scene");
        write(b_scene_file, b_scene);
        report = collect(request);
        require(report.complete() && count(report, AssetType::Prefab) == 3 && count(report, AssetType::Material) == 2 &&
            count(report, AssetType::Texture) == 2 && count(report, AssetType::Model) == 1,
            "Non-startup B-only dependency closure or shared UUID deduplication failed"); ++checks;
        auto b_missing = request; b_missing.artifact_registry.remove_uuid(b_texture.handle.uuid);
        const auto missing_b_report = collect(b_missing);
        require(!missing_b_report.complete() && std::any_of(missing_b_report.diagnostics.begin(), missing_b_report.diagnostics.end(), [](const auto& issue) {
            return issue.code == Code::Missing && issue.asset_uuid == "b-only-texture" &&
                std::find(issue.reference_chain.begin(), issue.reference_chain.end(), "scene-b") != issue.reference_chain.end();
        }), "B-only missing dependency must identify its Scene chain"); ++checks;
        auto disabled_b = b_missing; disabled_b.settings.scenes[0].enabled = false;
        report = collect(disabled_b);
        require(report.complete() && count(report, AssetType::Scene) == 1 && count(report, AssetType::Texture) == 1 &&
            count(report, AssetType::Prefab) == 2, "Disabled B must not contribute its missing dependencies"); ++checks;
        write(b_scene_file, scene_document());
        auto bad = request; bad.artifact_registry.remove_uuid("texture");
        require(has(collect(bad), Code::Missing), "Missing texture chain"); ++checks;
        prefab(request.project.assets_root / "Prefabs/B.prefab", "prefab-b", "prefab-a");
        require(has(collect(request), Code::Cycle), "Recursive Prefab cycle"); ++checks;
        prefab(request.project.assets_root / "Prefabs/B.prefab", "prefab-b", "material");
        bad = request; bad.artifact_dependencies.push_back(bad.artifact_dependencies[0]);
        require(has(collect(bad), Code::DuplicateUuid), "Duplicate metadata UUID"); ++checks;
        bad = request; bad.artifact_dependencies[0].format_version = 999;
        require(has(collect(bad), Code::StaleArtifact), "Stale Artifact version"); ++checks;
        bad = request; bad.artifact_dependencies[0].state = assets::ArtifactLifecycleState::ImportFailed;
        require(has(collect(bad), Code::ReimportRequired), "Reimport lifecycle"); ++checks;
        bad = request; bad.settings.project_uuid = "project-b";
        require(has(collect(bad), Code::ProjectMismatch), "Project isolation"); ++checks;
        bad = request; bad.settings.scenes.push_back(bad.settings.scenes[0]);
        require(has(collect(bad), Code::DuplicateUuid), "Duplicate enabled Scenes"); ++checks;
        std::stop_source stop; stop.request_stop();
        require(build::PlayerDependencyCollector::collect(request, stop.get_token()).cancelled, "Cancellation"); ++checks;
        assets::ModelContainerPackage package;
        const std::vector<std::shared_ptr<assets::MeshAsset>> meshes{std::make_shared<assets::MeshAsset>(mesh)};
        require(assets::pack_model_container(model, meshes, package, &error), error);
        require(assets::ModelContainerIndexWriter::write(package, artifact_root / "renamed/model.model", &error), error);
        bad = request; bad.artifact_dependencies[0].format_version = 2; bad.artifact_dependencies[0].dependencies = {"material"};
        bad.artifact_registry.remove_uuid("mesh");
        report = collect(bad);
        require(report.complete() && count(report, AssetType::Mesh) == 0 && count(report, AssetType::Texture) == 1,
            "Container embedded mesh identities must not demand external geometry files"); ++checks;
        auto override_material = material;
        override_material.handle.uuid = "override-only";
        require(assets::ModelArtifactWriter::write(override_material, artifact_root / "override.material", &error), error);
        entry(bad.artifact_registry, override_material.handle.uuid, AssetType::Material, "override.material");
        auto mapped_model = model;
        mapped_model.material_remaps[material.handle.uuid] = override_material.handle.uuid;
        require(assets::pack_model_container(mapped_model, meshes, package, &error) &&
            assets::ModelContainerIndexWriter::write(package, artifact_root / "renamed/model.model", &error), error);
        report = collect(bad);
        require(report.complete() && count(report, AssetType::Material) == 2,
            "UUID material override target was omitted from package dependency graph"); ++checks;
        auto authored_request=bad;
        authored_request.artifact_registry.remove_uuid(override_material.handle.uuid);
        auto authored_only_texture=texture;authored_only_texture.handle.uuid="authored-only-texture";
        require(assets::ModelArtifactWriter::write(authored_only_texture,artifact_root/"authored.texture",&error),error);
        entry(authored_request.artifact_registry,authored_only_texture.handle.uuid,AssetType::Texture,"authored.texture");
        ::MaterialAsset authored;authored.handle=override_material.handle;authored.name="Authored";
        assets::MaterialTextureBinding authored_texture;authored_texture.texture_ref=authored_only_texture.handle;authored.textures.push_back(authored_texture);
        require(MaterialAssetSerializer::save(authored,request.project.assets_root/"Shared.mat",&error),error);
        entry(authored_request.asset_registry,authored.handle.uuid,AssetType::Material,"Shared.mat");
        const auto authored_report=collect(authored_request);
        require(authored_report.complete()&&count(authored_report,AssetType::Texture)==2,"authored texture dependency was not packaged");++checks;
        authored_request.artifact_registry.remove_uuid(authored_only_texture.handle.uuid);
        require(!collect(authored_request).complete(),"missing authored texture silently omitted");++checks;
        require(assets::ModelArtifactWriter::write(model, artifact_root / "renamed/model.model", &error), error);
        bad = request; bad.max_dependencies = 1;
        require(has(collect(bad), Code::LimitExceeded), "Graph budget"); ++checks;
        input::InputActionAsset actions; actions.uuid = "actions"; actions.name = "Inputs";
        require(assets::InputActionAssetSerializer::save(request.project, actions, request.project.assets_root / "Inputs.input").success(), "Input fixture");
        entry(request.asset_registry, "actions", AssetType::InputAction, "Inputs.input");
        request.input_action_asset_uuids = {"actions", "actions"};
        require(count(collect(request), AssetType::InputAction) == 1, "Selected project input dependency"); ++checks;
        // Source hashes are read only, and sources never become package files.
        const auto source = request.project.assets_root / "source.fbx";
        write(source, Json{{"geometry", 1}});
        assets::ModelSourceMeta meta; meta.source_uuid = "import-source";
        meta.source_path = "source.fbx"; meta.source_hash = assets::calculate_model_file_hash(source, &error);
        meta.settings_hash = "captured-settings"; meta.model_artifact_uuid = "model";
        require(assets::save_model_source_meta(meta, assets::model_meta_path(source), &error), error);
        bad = request; bad.artifact_dependencies[0].source_uuid = meta.source_uuid;
        bad.artifact_dependencies[0].source_path = meta.source_path;
        require(collect(bad).complete(), "Unchanged import source"); ++checks;
        write(source, Json{{"geometry", 2}});
        require(has(collect(bad), Code::ReimportRequired), "Changed source hash"); ++checks;
        write(source, Json{{"geometry", 1}});
        meta.importer_version = 1;
        require(assets::save_model_source_meta(meta, assets::model_meta_path(source), &error), error);
        require(has(collect(bad), Code::ReimportRequired), "Old importer version"); ++checks;
        bad = request;
        bad.artifact_registry.remove_uuid("texture");
        entry(bad.asset_registry, "texture", AssetType::Font, "different.ttf");
        write(request.project.assets_root / "different.ttf", Json{});
        require(has(collect(bad), Code::TypeMismatch), "Typed dependency mismatch"); ++checks;
        bad = request;
        entry(bad.asset_registry, "texture", AssetType::Font, "different.ttf");
        require(has(collect(bad), Code::DuplicateUuid), "Cross-registry conflicting UUID"); ++checks;
        auto broken_scene = scene_document();
        broken_scene["game_objects"][0]["parent_id"] = "object";
        write(request.project.assets_root / core::path_from_utf8("场景/scene-a.scene"), broken_scene);
        require(has(collect(request), Code::InvalidDocument), "Corrupt Scene hierarchy"); ++checks;
        write(request.project.assets_root / core::path_from_utf8("场景/scene-a.scene"), scene_document());
        auto builtins = scene_document();
        builtins["game_objects"][0]["components"].push_back({{"type", "MeshRenderer"},
            {"mesh_ref", {{"uuid", "mesh:primitive:cube"}}}, {"material_ref", {{"uuid", "material:default"}}}});
        write(request.project.assets_root / core::path_from_utf8("场景/scene-a.scene"), builtins);
        report = collect(request);
        require(report.complete() && count(report, AssetType::Mesh) == 2 && count(report, AssetType::Material) == 2 &&
            report.by_type.at(AssetType::Mesh)[1].storage == build::DependencyStorage::Builtin, "Builtins need no disk file"); ++checks;
        auto object_binding=scene_document();
        object_binding["game_objects"][0]["components"][0]["material_overrides"]=Json::array({
            {{"slot_id","model-slot-v1 guarded-source"},{"material_ref",{{"uuid","object-only-mat"}}}}});
        ::MaterialAsset object_material;object_material.handle.uuid="object-only-mat";object_material.name="Object override";
        require(MaterialAssetSerializer::save(object_material,request.project.assets_root/"object.mat",&error),error);
        entry(request.asset_registry,object_material.handle.uuid,AssetType::Material,"object.mat");
        write(request.project.assets_root / core::path_from_utf8("场景/scene-a.scene"),object_binding);
        report=collect(request);
        require(report.complete()&&count(report,AssetType::Material)==2,"Object Model material override missing from Player dependency closure");++checks;
        request.asset_registry.remove_uuid(object_material.handle.uuid);
        require(has(collect(request),Code::Missing),"Missing object override silently dropped from Player");++checks;
        write(request.project.assets_root / core::path_from_utf8("场景/scene-a.scene"),scene_document());
        // Missing source Artifact may never silently fall back to packing arbitrary source images.
        bad = request; bad.artifact_registry.remove_uuid("texture");
        entry(bad.asset_registry, "texture", AssetType::Texture, "source.png");
        write(request.project.assets_root / "source.png", Json{});
        require(has(collect(bad), Code::ReimportRequired), "Source-only texture requires runtime Artifact"); ++checks;
        std::filesystem::remove_all(root); // Exactly the unique fixture directory owned by this test.
        std::cout << "PlayerDependencyCollector: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "PlayerDependencyCollector failure after " << checks << " checks: " << e.what() << '\n';
        std::filesystem::remove_all(root);
        return 1;
    }
}
