#include "build/PlayerBuildPreflight.h"
#include "core/EngineVersionCompatibility.h"
#include "core/ProjectDescriptor.h"
#include "core/Utf8Path.h"
#include "assets/AssetUuid.h"
#include "assets/input/InputActionAssetSerializer.h"
#include "assets/artifact/ArtifactHeader.h"

#include <nlohmann/json.hpp>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
using namespace sentwin;
using Json = nlohmann::json;
using Code = build::PreflightCode;
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
void write(const std::filesystem::path& path, const std::string& bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary); stream << bytes;
    require(static_cast<bool>(stream), "Fixture write failed");
}
void artifact(const std::filesystem::path& path, const std::string& uuid, assets::AssetType type) {
    // Header/identity fixture, never used as drawable geometry.
    std::string metadata;
    auto append = [](std::string& bytes, std::uint64_t value, int count) {
        for (int index = 0; index < count; ++index) bytes += static_cast<char>((value >> (index * 8)) & 255);
    };
    append(metadata, uuid.size(), 4); metadata += uuid;
    append(metadata, 7, 4); metadata += "Fixture";
    std::string bytes(assets::kArtifactMagic.begin(), assets::kArtifactMagic.end());
    append(bytes, assets::kArtifactEndianMarker, 4);
    append(bytes, assets::kArtifactHeaderVersion, 2); append(bytes, assets::artifact_asset_type_code(type), 2);
    append(bytes, assets::kBinaryArtifactFormatVersion, 4); append(bytes, 0, 4);
    append(bytes, assets::kArtifactHeaderSizeV1, 4);
    append(bytes, assets::kArtifactHeaderSizeV1 + metadata.size(), 8);
    append(bytes, assets::kArtifactHeaderSizeV1, 8); append(bytes, metadata.size(), 8);
    append(bytes, 0, 8); append(bytes, 0, 4); append(bytes, 0, 4); bytes.append(32, '\0');
    bytes += metadata; write(path, bytes);
}
Json transform() { return {{"type", "Transform"}, {"position", {0,0,0}}, {"rotation", {0,0,0}}, {"scale", {1,1,1}}}; }
Json scene() { return {{"version", 5}, {"game_objects", Json::array({
    {{"id", "object-1"}, {"parent_id", ""}, {"name", "中文对象"}, {"active", true},
        {"components", Json::array({transform(), {{"type", "MeshRenderer"},
            {"mesh_ref", {{"uuid", "mesh:primitive:cube"}}}, {"material_ref", {{"uuid", "material:default"}}}}})}}})}}; }
void entry(assets::AssetRegistry& registry, std::string uuid, assets::AssetType type, std::filesystem::path path) {
    assets::AssetRegistryEntry value;
    value.handle.uuid = std::move(uuid); value.type = type; value.relative_path = std::move(path);
    require(registry.register_asset(value) == assets::AssetRegistrationResult::Added, "Fixture registry failed");
}
bool error(const build::PlayerBuildPreflightReport& report, Code code) {
    for (const auto& issue : report.errors) if (issue.code == code) return true;
    return false;
}
bool warning(const build::PlayerBuildPreflightReport& report, const std::string& uuid) {
    for (const auto& issue : report.warnings) if (issue.asset_uuid == uuid) return true;
    return false;
}
build::PlayerBuildPreflightReport result(build::PlayerBuildPreflight& job, const std::string& uuid, std::uint64_t generation) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (std::chrono::steady_clock::now() < deadline) {
        if (auto report = job.try_take_result(uuid, generation)) return std::move(*report);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    throw std::runtime_error("Preflight timed out");
}
build::PlayerBuildPreflightReport run(build::PlayerBuildPreflightRequest request) {
    const auto uuid = request.project.project_uuid;
    const auto generation = request.request_generation;
    build::PlayerBuildPreflight job;
    require(job.start(std::move(request)), "Background start failed");
    return result(job, uuid, generation);
}
}
int main() {
    using namespace sentwin;
    const auto root = std::filesystem::temp_directory_path() / core::path_from_utf8("SenTwin 构建预检 " + generate_asset_uuid());
    bool passed = true;
    try {
        build::PlayerBuildPreflightRequest request;
        request.project = core::ProjectContext::legacy_development(root / core::path_from_utf8("项目"), "预检测试", generate_asset_uuid());
        core::ProjectDescriptor descriptor;
        descriptor.project_name = request.project.project_name;
        descriptor.project_uuid = request.project.project_uuid;
        descriptor.engine_version = core::current_engine_version();
        std::filesystem::create_directories(request.project.project_root);
        require(core::ProjectDescriptorSerializer::save(request.project.project_file, descriptor), "Project fixture failed");
        request.settings.project_uuid = request.project.project_uuid;
        request.settings.scenes = {{"scene-a", core::path_from_utf8("assets/场景/入口.scene"), true},
            {"scene-b", "assets/Scenes/Second.scene", true}, {"disabled", "assets/Bad.scene", false}};
        request.settings.startup_scene_uuid = "scene-b";
        request.output_directory = root / "Output";
        request.editor_installation_root = root / "EditorInstall";
        request.hub_installation_root = root / "HubInstall";
        request.player_build_version = core::current_engine_version();
        request.request_generation = 1;
        const auto path_a = request.project.assets_root / core::path_from_utf8("场景/入口.scene");
        const auto path_b = request.project.assets_root / "Scenes/Second.scene";
        entry(request.asset_registry, "scene-a", assets::AssetType::Scene, core::path_from_utf8("场景/入口.scene"));
        entry(request.asset_registry, "scene-b", assets::AssetType::Scene, "Scenes/Second.scene");
        write(path_a, scene().dump()); write(path_b, scene().dump());
        auto meta_a = path_a; meta_a += ".meta";
        auto meta_b = path_b; meta_b += ".meta";
        write(meta_a, Json{{"version", 1}, {"assetType", "Scene"}, {"uuid", "scene-a"}}.dump());

        write(meta_b, Json{{"version", 1}, {"assetType", "Scene"}, {"uuid", "scene-b"}}.dump());
        auto report = run(request);
        for (const auto& issue : report.errors) std::cerr << issue.message << '\n';
        require(report.can_build() && report.warnings.empty() && report.scenes.size() == 2 &&
            report.scenes[0].asset_uuid == "scene-a" && report.scenes[1].startup && !std::filesystem::exists(request.output_directory),
            "Valid project/order/disabled Scene must pass without creating output files");
        auto lights = scene();
        lights["game_objects"][0]["components"].push_back({{"type", "PointLight"}, {"data_version", 1},
            {"color", {1,1,1}}, {"intensity", 1}, {"range", 10}});
        lights["game_objects"][0]["components"].push_back({{"type", "SpotLight"}, {"data_version", 1},
            {"color", {1,1,1}}, {"intensity", 1}, {"range", 10}, {"inner_spot_angle", 30}, {"outer_spot_angle", 30}});
        write(path_a, lights.dump());
        require(run(request).can_build(), "Point/Spot and equal cone angles must pass Player preflight");
        lights["game_objects"][0]["components"].back()["inner_spot_angle"] = 60;
        write(path_a, lights.dump());
        require(!run(request).can_build(), "Invalid cone must fail Player preflight");
        lights["game_objects"][0]["components"].back()["inner_spot_angle"] = 30;
        lights["game_objects"][0]["components"].back()["range"] = 0;
        write(path_a, lights.dump());
        require(!run(request).can_build(), "Invalid Range must fail Player preflight");
        auto shadow_lights=lights;
        for(auto& light:shadow_lights["game_objects"][0]["components"]) {
            const auto type=light.value("type","");if(type!="PointLight" && type!="SpotLight")continue;
            light["range"]=10;light["data_version"]=2;
            light["shadow"]={{"cast_shadows",true},{"strength",.7},{"depth_bias",.003},{"normal_bias",.04},{"resolution",512}};
        }
        write(path_a,shadow_lights.dump());require(run(request).can_build(),"Current Point/Spot shadow configuration must publish");
        auto bad_shadow=shadow_lights;bad_shadow["game_objects"][0]["components"].back()["shadow"]["resolution"]=2048;
        write(path_a,bad_shadow.dump());require(!run(request).can_build(),"Unsupported local shadow resolution rejected at preflight");
        bad_shadow=shadow_lights;bad_shadow["game_objects"][0]["components"].back()["shadow"].erase("strength");
        write(path_a,bad_shadow.dump());require(!run(request).can_build(),"Incomplete v2 shadow configuration must fail preflight");
        bad_shadow=shadow_lights;bad_shadow["game_objects"][0]["components"].back()["data_version"]=3;
        write(path_a,bad_shadow.dump());require(!run(request).can_build(),"Future local light version must fail preflight");
        write(path_a, scene().dump());
        auto invalid = request;
        {
            auto canvas=scene();auto& components=canvas["game_objects"][0]["components"];
            components.push_back({{"type","UICanvas"},{"data_version",2},{"render_mode","WorldSpace"},
                {"world_size",{300,60}},{"world_pivot",{.5,.5}},{"world_units_per_ui_unit",.01},{"world_pointer_mode","Disabled"}});
            write(path_a,canvas.dump());require(run(request).can_build(),"Current World Canvas must publish");
            components.back()["world_units_per_ui_unit"]=0;write(path_a,canvas.dump());require(!run(request).can_build(),"Invalid World Canvas must fail preflight");
            components.back()["data_version"]=99;write(path_a,canvas.dump());require(!run(request).can_build(),"Future Canvas version must fail preflight");
            write(path_a,scene().dump());
        }
        const auto renamed = request.project.assets_root / core::path_from_utf8("场景/改名.scene");
        auto renamed_meta = renamed; renamed_meta += ".meta";
        std::filesystem::rename(path_a, renamed); std::filesystem::rename(meta_a, renamed_meta);
        invalid.asset_registry.apply_moved(core::path_from_utf8("场景/入口.scene"), core::path_from_utf8("场景/改名.scene"));
        report = run(invalid);
        require(report.can_build() && report.scenes[0].relative_path == core::path_from_utf8("assets/场景/改名.scene"),
            "Scene list must resolve moved files by UUID, not stale diagnostic path");
        std::filesystem::rename(renamed, path_a); std::filesystem::rename(renamed_meta, meta_a);
        invalid = request;
        invalid.asset_registry.remove_by_uuid("scene-b");
        require(error(run(invalid), Code::StartupSceneMissing), "Missing startup must block build");
        invalid = request; invalid.settings.scenes[1].enabled = false;
        require(!run(invalid).can_build(), "Disabled startup must block build");
        invalid = request; invalid.settings.scenes.clear(); invalid.settings.startup_scene_uuid.clear();
        require(error(run(invalid), Code::StartupSceneMissing), "Empty Scene table cannot build");
        write(path_b, "{broken");
        require(error(run(request), Code::InvalidScene), "Corrupt startup Scene must block");
        write(path_b, scene().dump());
        auto corrupt = scene(); corrupt["version"] = 99;
        write(path_a, corrupt.dump());
        require(error(run(request), Code::InvalidScene), "Unknown Scene version must block");
        corrupt = scene(); corrupt["game_objects"].push_back(corrupt["game_objects"][0]);
        write(path_a, corrupt.dump());
        require(error(run(request), Code::InvalidScene), "Duplicate object IDs must block");
        corrupt = scene(); corrupt["game_objects"][0]["parent_id"] = "object-1";
        write(path_a, corrupt.dump());
        require(error(run(request), Code::InvalidScene), "Hierarchy cycle must block");
        corrupt = scene();
        corrupt["game_objects"][0]["components"].push_back({{"type", "Behavior"}, {"behavior_type_id", "builtin.rotator"},
            {"serialized_properties", Json::array({{{"id", "speed"}, {"value_type", "vec3"}, {"value", {0,30,0}}},
                {{"id", "count"}, {"value_type", "int"}, {"value", 1}}})}});
        write(path_a, corrupt.dump());
        require(run(request).can_build(), "Current Scene Behavior property schema must pass");
        corrupt["game_objects"][0]["components"][2]["serialized_properties"][0]["value"] = "broken";
        write(path_a, corrupt.dump());
        require(error(run(request), Code::InvalidScene), "Broken Behavior property must block");
        write(path_a, scene().dump());
        write(meta_a, Json{{"version", 1}, {"assetType", "Scene"}, {"uuid", "wrong"}}.dump());
        require(error(run(request), Code::InvalidScene), "Stale Scene metadata must block");
        write(meta_a, Json{{"version", 1}, {"assetType", "Scene"}, {"uuid", "scene-a"}}.dump());

        auto missing = scene();
        auto& object = missing["game_objects"][0];
        object["components"][1]["mesh_ref"]["uuid"] = "missing-mesh";
        object["components"][1]["material_ref"]["uuid"] = "missing-material";
        object["components"].push_back({{"type", "Model"}, {"model_ref", {{"uuid", "missing-model"}}}});
        object["components"].push_back({{"type", "UIRect"}});
        object["components"].push_back({{"type", "UIImage"}, {"texture_uuid", "missing-texture"}});
        object["prefab_instance"] = {{"asset_uuid", "missing-prefab"}, {"node_id", "node-1"}, {"instance_root_id", "object-1"}};
        write(path_a, missing.dump());
        invalid = request; invalid.input_action_asset_uuid = "missing-input";
        report = run(invalid);
        require(report.can_build() && warning(report, "missing-model") && warning(report, "missing-mesh") &&
            warning(report, "missing-material") && warning(report, "missing-texture") && warning(report, "missing-prefab") &&
            warning(report, "missing-input"), "Missing resources must warn without suppressing Scene data");
        write(path_a, scene().dump());

        auto with_model = scene();
        with_model["game_objects"][0]["components"].push_back({{"type", "Model"}, {"model_ref", {{"uuid", "model-artifact"}}}});
        write(path_a, with_model.dump());
        invalid = request;
        entry(invalid.artifact_registry, "model-artifact", assets::AssetType::Model, "fixture.model");
        artifact(request.project.library_root / "Artifacts/fixture.model", "model-artifact", assets::AssetType::Model);
        require(error(run(invalid), Code::DependencyMetadataMissing), "Unknown dependency metadata must block completeness claims");
        assets::PersistentArtifactEntry dependency;
        dependency.uuid = "model-artifact"; dependency.type = assets::AssetType::Model;
        dependency.relative_path = "fixture.model"; dependency.dependencies = {"missing-dependent-texture"};
        invalid.artifact_dependencies.push_back(dependency);
        report = run(invalid);
        require(report.can_build() && warning(report, "missing-dependent-texture"), "Registry dependency closure must expose missing dependencies");
        invalid.artifact_dependencies[0].dependencies = {"model-artifact"};
        require(run(invalid).can_build(), "Shared/cyclic asset dependency traversal must terminate");
        write(path_a, scene().dump());

        auto with_prefab = scene();
        with_prefab["game_objects"][0]["prefab_instance"] = {{"asset_uuid", "legacy-prefab"},
            {"node_id", "object-1"}, {"instance_root_id", "object-1"}};
        write(path_a, with_prefab.dump());
        invalid = request;
        entry(invalid.asset_registry, "legacy-prefab", assets::AssetType::Prefab, "Legacy.prefab");
        Json prefab{{"asset_type", "\x4e\x65\x78\x75\x73.Prefab"}, {"format_version", 1},
            {"asset_uuid", "legacy-prefab"}, {"root_node_id", "object-1"},
            {"nodes", scene()["game_objects"]}};
        prefab["nodes"][0]["components"][0].erase("rotation");
        prefab["nodes"][0]["components"][0]["rotation_xyzw"] = {0, 0, 0, 1};
        const auto prefab_file = request.project.assets_root / "Legacy.prefab";
        write(prefab_file, prefab.dump());
        report = run(invalid);
        require(report.can_build() && !warning(report, "legacy-prefab"),
            "Pre-branding Prefab identity must remain valid during Player preflight");
        prefab["asset_type"] = "Unknown.Prefab";
        write(prefab_file, prefab.dump());
        require(warning(run(invalid), "legacy-prefab"), "Unknown Prefab identity must still be rejected");
        write(path_a, scene().dump());

        const auto input_file = request.project.assets_root / "Gameplay.input";
        const auto input = assets::make_default_input_action_asset("input-asset");
        require(assets::InputActionAssetSerializer::save(request.project, input, input_file).success(), "Input fixture failed");
        invalid = request; entry(invalid.asset_registry, "input-asset", assets::AssetType::InputAction, "Gameplay.input");
        invalid.input_action_asset_uuid = "input-asset";
        require(run(invalid).can_build(), "Valid registered Input Action must resolve");
        write(input_file, "{broken");
        require(warning(run(invalid), "input-asset"), "Damaged optional Input Action must warn");

        for (const auto& output : {request.project.assets_root, request.project.library_root / "Build",
                request.project.project_root, request.editor_installation_root / "Player", request.hub_installation_root,
                root, std::filesystem::path{"relative-output"}}) {
            invalid = request; invalid.output_directory = output;
            require(error(run(invalid), Code::UnsafeOutputDirectory), "Protected/ancestor/relative output must block");
        }
        write(request.output_directory / "user-file.txt", "must remain");
        require(error(run(request), Code::UnsafeOutputDirectory) && std::filesystem::exists(request.output_directory / "user-file.txt"),
            "Nonempty output must not be overwritten");
        std::filesystem::remove_all(request.output_directory);
        std::filesystem::create_directories(request.output_directory);
        require(run(request).can_build() && std::filesystem::is_empty(request.output_directory), "Existing empty output may pass without writing");
        invalid = request; invalid.editor_installation_root.clear();
        require(error(run(invalid), Code::UnsafeOutputDirectory), "Unknown installation boundary must block");
        invalid = request; invalid.player_build_version = "99.0.0";
        require(error(run(invalid), Code::VersionMismatch), "Player version mismatch must block");

        invalid = request; invalid.scripts.latest_failed = true; invalid.scripts.latest_diagnostic = "CS1002";
        require(error(run(invalid), Code::ScriptCompileFailed), "Latest failed compile must block even if an older DLL exists");
        invalid = request; invalid.script_compile_pending = true;
        require(error(run(invalid), Code::ScriptCompilePending), "Pending compile must block");
        invalid = request;
        entry(invalid.asset_registry, "script-asset", assets::AssetType::CSharpScript, "Example.cs");
        write(request.project.assets_root / "Example.cs", "abc");
        require(error(run(invalid), Code::ScriptAssemblyInvalid), "Sources without published assemblies must block");
        constexpr const char* abc_hash = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
        // Value-contract fixture: no .NET code is loaded or compiled by preflight.
        const auto assembly_root = request.project.library_root / "ScriptAssemblies";
        invalid.scripts = {request.project.project_uuid, 1, 7, assembly_root / "ProjectScripts.dll",
            assembly_root / "ScriptManifest.json", {}, true, false};
        write(invalid.scripts.assembly_path, "abc");
        const Json manifest{{"formatVersion", 2}, {"projectUuid", request.project.project_uuid}, {"generation", 7},
            {"assemblySha256", abc_hash}, {"sources", Json::array({{{"assetUuid", "script-asset"}, {"sha256", abc_hash}}})},
            {"types", Json::array({{{"typeId", "script.fixture"}, {"sourceAssetUuids", {"script-asset"}}}})}};
        write(invalid.scripts.manifest_path, manifest.dump());
        require(run(invalid).can_build(), "Current published assembly/source hashes must pass the value contract");
        auto scripted = scene();
        scripted["game_objects"][0]["components"].push_back({{"type", "Script"}, {"script_asset_uuid", "script-asset"},
            {"script_type_id", "script.fixture"}, {"serialized_properties", Json::array()}});
        write(path_a, scripted.dump());
        require(run(invalid).can_build(), "Scene Script TypeId must resolve to its published source");
        scripted["game_objects"][0]["components"][2]["script_type_id"] = "script.not-published";
        write(path_a, scripted.dump());
        require(error(run(invalid), Code::ScriptAssemblyInvalid), "Unpublished Script TypeId must block");
        write(path_a, scene().dump());
        write(invalid.scripts.assembly_path, "changed");
        require(error(run(invalid), Code::ScriptAssemblyInvalid), "Changed published assembly must block");
        write(invalid.scripts.assembly_path, "abc"); write(request.project.assets_root / "Example.cs", "changed source");
        require(error(run(invalid), Code::ScriptAssemblyInvalid), "Sources changed since compile must block");

        build::PlayerBuildPreflight job;
        require(job.start(request), "Async start failed");
        require(error(result(job, "other-project", 1), Code::AsyncResultExpired), "Cross-project result must expire");
        require(job.start(request), "Async restart failed");
        require(error(result(job, request.project.project_uuid, 99), Code::AsyncResultExpired), "Old request generation must expire");
        require(job.start(request), "Cancel start failed"); job.cancel();
        require(result(job, request.project.project_uuid, 1).cancelled, "Cancellation must prevent a buildable report");
        require(!std::filesystem::exists(root / "Output" / "Player.exe"), "Preflight must not copy/build Player files");
    } catch (const std::exception& e) { std::cerr << "FAILED: " << e.what() << '\n'; passed = false; }
    std::error_code error; std::filesystem::remove_all(root, error);
    std::cout << (passed ? "Player build preflight tests passed\n" : "Player build preflight tests failed\n");
    return passed ? 0 : 1;
}
