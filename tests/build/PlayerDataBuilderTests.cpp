#include "build/PlayerDataBuilder.h"
#include "player/PlayerRuntimeContext.h"
#include "player/PlayerSceneSession.h"
#include "scene/Scene.h"
#include "core/Utf8Path.h"
#include "core/Log.h"
#include "assets/artifact/ModelArtifact.h"
#include "assets/AssetUuid.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <algorithm>
#define NOMINMAX
#include <windows.h>

namespace {
namespace fs = std::filesystem;
using namespace sentwin;
using Json = nlohmann::json;
using Status = player::PlayerPackageStatus;
void require(bool value, const std::string& message) { if (!value) throw std::runtime_error(message); }
void bytes(const fs::path& path, const std::string& value) {
    fs::create_directories(path.parent_path()); std::ofstream stream(path, std::ios::binary); stream << value;
    require(static_cast<bool>(stream), "Fixture write failed");
}
void json(const fs::path& path, const Json& value) { bytes(path, value.dump(2)); }
std::string read(const fs::path& path) { std::ifstream stream(path, std::ios::binary); return {std::istreambuf_iterator<char>(stream), {}}; }
void entry(assets::AssetRegistry& registry, const std::string& id, assets::AssetType type, const fs::path& path) {
    assets::AssetRegistryEntry e; e.handle.uuid = id; e.type = type; e.relative_path = path;
    require(registry.register_asset(e) == assets::AssetRegistrationResult::Added, "Fixture Registry failed");
}
void recollect(build::PlayerDataBuildRequest& r) { r.dependencies = build::PlayerDependencyCollector::collect(r.dependency_request); }
build::PlayerDataBuildResult run(const build::PlayerDataBuildRequest& r) { return build::PlayerDataBuilder::build(r); }
void compile(const fs::path& dotnet, const fs::path& compiler, const fs::path& request) {
    std::wstring command = L"\"" + dotnet.wstring() + L"\" \"" + compiler.wstring() + L"\" \"" + request.wstring() + L"\"";
    STARTUPINFOW startup{}; startup.cb = sizeof(startup); PROCESS_INFORMATION process{};
    require(CreateProcessW(dotnet.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
        nullptr, request.parent_path().c_str(), &startup, &process) != FALSE, "Could not start real Script compiler");
    const auto wait = WaitForSingleObject(process.hProcess, 30000);
    DWORD exit = 1; GetExitCodeProcess(process.hProcess, &exit);
    if (wait != WAIT_OBJECT_0) { TerminateProcess(process.hProcess, 1); WaitForSingleObject(process.hProcess, 5000); }
    CloseHandle(process.hThread); CloseHandle(process.hProcess);
    require(wait == WAIT_OBJECT_0 && exit == 0, "Real Script compilation failed/timed out");
}
}
int wmain(int argc, wchar_t** argv) {
    using namespace sentwin;
    const auto root = fs::temp_directory_path() / core::path_from_utf8("SenTwin 数据包 " + generate_asset_uuid());
    int checks = 0;
    try {
        require(argc == 4, "Expected dotnet, ScriptCompiler and ScriptCore arguments");
        const fs::path dotnet(argv[1]), compiler(argv[2]), script_core(argv[3]);
        build::PlayerDataBuildRequest request;
        auto& r = request.dependency_request;
        r.project = core::ProjectContext::legacy_development(root / core::path_from_utf8("项目"), "测试", "package-project");
        require(r.project.ensure_writable_directories(), "Project directories");
        r.settings.project_uuid = r.project.project_uuid; r.settings.product_name = "中文 Player";
        r.settings.scenes = {{"main", "Assets/old-name.nscene", true}, {"second", "Assets/unused-path.nscene", true}, {"unused", {}, false}};
        r.settings.startup_scene_uuid = "main";
        const Json transform{{"type", "Transform"}, {"position", {0,0,0}}, {"rotation", {0,0,0}}, {"scale", {1,1,1}}};
        const Json document{{"version", 6}, {"display_settings",scene::display_settings_json({scene::ToneMapping::FilmicFit,2.5f})}, {"game_objects", Json::array({{{"id", "cube"}, {"name", "中文对象"},
            {"parent_id", ""}, {"active", true}, {"components", Json::array({transform, {{"type", "UIRect"}},
                {{"type", "UIImage"}, {"texture_uuid", "texture"}}})}}})}};
        for (const auto* id : {"main", "second"}) {
            const auto path = core::path_from_utf8(std::string("场景/") + id + ".nscene");
            entry(r.asset_registry, id, assets::AssetType::Scene, path); json(r.project.assets_root / path, document);
        }
        assets::TextureAsset texture; texture.handle.uuid = "texture"; texture.name = "Texture";
        texture.width = texture.height = 1; texture.format = assets::PixelFormat::Rgba8Unorm;
        texture.mip_levels = {{1,1,1,0,0,0,4}}; texture.data.assign(4, std::byte{255});
        std::string error;
        const auto texture_path = r.project.artifact_root() / "different-name.texture";
        require(assets::ModelArtifactWriter::write(texture, texture_path, &error), error);
        entry(r.artifact_registry, "texture", assets::AssetType::Texture, "different-name.texture");
        auto unique_texture = texture; unique_texture.handle.uuid = "texture-b";
        require(assets::ModelArtifactWriter::write(unique_texture, r.project.artifact_root() / "b.texture", &error), error);
        entry(r.artifact_registry, "texture-b", assets::AssetType::Texture, "b.texture");
        auto second_document = document;
        auto b_object = document["game_objects"][0]; b_object["id"] = "b-only";
        b_object["components"][2]["texture_uuid"] = "texture-b";
        second_document["game_objects"].push_back(b_object);
        const auto second_source = r.project.assets_root / core::path_from_utf8("场景/second.nscene");
        json(second_source, second_document);
        // A disabled Scene exists on disk but its missing dependency must not become a build root.
        entry(r.asset_registry, "unused", assets::AssetType::Scene, "Disabled.scene");
        auto disabled_document = document;
        disabled_document["game_objects"][0]["components"][2]["texture_uuid"] = "disabled-missing";
        json(r.project.assets_root / "Disabled.scene", disabled_document);
        request.output_directory = root / "Output";
        request.editor_installation_root = root / "Editor"; request.hub_installation_root = root / "Hub";
        for (const auto* shader : {"mesh.vert.spv", "mesh.frag.spv", "mesh_point_shadow.frag.spv",
                "procedural_sky.vert.spv", "procedural_sky.frag.spv",
                "grid.vert.spv", "grid.frag.spv",
                "runtime_ui_rect.vert.spv", "runtime_ui_rect.frag.spv",
                "runtime_ui_world.vert.spv",
                "runtime_ui_text.vert.spv", "runtime_ui_text.frag.spv",
                "runtime_ui_texture.vert.spv", "runtime_ui_texture.frag.spv",
                "shadow_depth.vert.spv", "spot_shadow_depth.vert.spv", "spot_shadow_depth.frag.spv", "hiz_build.comp.spv", "occlusion_cull.comp.spv",
                "player_present.vert.spv", "player_present.frag.spv", "view_display.frag.spv"}) {
            const auto path = request.editor_installation_root / "Shaders" / shader;
            std::string spirv(20, '\0'); spirv[0] = 3; spirv[1] = 2; spirv[2] = 35; spirv[3] = 7;
            bytes(path, spirv); request.runtime_files.push_back({path, fs::path("Shaders") / shader});
        }
        const auto font = request.editor_installation_root / "Fonts/Inter-Regular.otf";
        bytes(font, "font-fixture"); request.runtime_files.push_back({font, "Fonts/Inter-Regular.otf"});
        bytes(r.project.assets_root / "not-referenced.fbx", "unused");
        bytes(r.project.library_root / "PreviewCache/thumbnail.png", "unused");
        recollect(request);
        auto built = run(request);
        require(built.success(), "Data build: " + built.result.message); ++checks;
        player::PlayerManifest manifest;
        require(player::load_player_manifest(request.output_directory / "PlayerManifest.json", manifest).success() &&
            player::verify_player_data(manifest, request.output_directory / "Data").success() && manifest.scenes.size() == 2 &&
            manifest.scenes[0].asset_uuid == "main" && manifest.resources.size() == 4, "Manifest roundtrip/order/integrity"); ++checks;
        require(read(request.output_directory / "Data" / manifest.scenes[0].relative_path) == document.dump(2), "Scene bytes were rewritten"); ++checks;
        require(std::all_of(manifest.scenes.begin(), manifest.scenes.end(), [](const auto& scene) {
            return scene.relative_path.extension() == ".scene";
        }), "New Player output must use canonical Scene extensions even for legacy source files"); ++checks;
        const auto packaged_texture = std::find_if(manifest.resources.begin(), manifest.resources.end(), [](const auto& e) { return e.asset_uuid == "texture"; });
        require(packaged_texture != manifest.resources.end() && read(request.output_directory / "Data" / packaged_texture->relative_path) == read(texture_path), "Artifact bytes changed"); ++checks;
        const auto serialized = read(request.output_directory / "PlayerManifest.json");
        require(serialized.find(core::path_to_utf8(r.project.project_root)) == std::string::npos && serialized.find(".nproject") == std::string::npos &&
            !fs::exists(request.output_directory / "Data/PreviewCache") && !fs::exists(request.output_directory / "Data/not-referenced.fbx"), "Source paths/unused content leaked into package"); ++checks;
        require(std::count_if(manifest.resources.begin(), manifest.resources.end(), [](const auto& resource) {
            return resource.asset_uuid == "texture";
        }) == 1 && std::any_of(manifest.resources.begin(), manifest.resources.end(), [](const auto& resource) {
            return resource.asset_uuid == "texture-b";
        }) && std::none_of(manifest.resources.begin(), manifest.resources.end(), [](const auto& resource) {
            return resource.asset_uuid == "unused" || resource.asset_uuid == "disabled-missing";
        }), "Shared identity / B-only dependency / disabled Scene publication"); ++checks;
        auto missing_b = request; missing_b.output_directory = root / "MissingB";
        missing_b.dependency_request.artifact_registry.remove_uuid("texture-b");
        recollect(missing_b);
        require(!missing_b.dependencies.complete() && run(missing_b).result.status == Status::InvalidDependencies &&
            !fs::exists(missing_b.output_directory), "B-only missing dependency must block publication"); ++checks;
        const auto corrupt_manifest = root / "CorruptManifest.json";
        bytes(corrupt_manifest, "{broken");
        auto unchanged = manifest;
        require(player::load_player_manifest(corrupt_manifest, unchanged).status == Status::InvalidManifest &&
            unchanged.startup_scene_uuid == manifest.startup_scene_uuid, "Malformed manifest must not replace output"); ++checks;
        auto unsafe_json = Json::parse(serialized);
        unsafe_json["Files"][0]["RelativePath"] = "../outside.bin";
        json(corrupt_manifest, unsafe_json);
        require(player::load_player_manifest(corrupt_manifest, unchanged).status == Status::UnsafePath, "Loaded manifest traversal rejected"); ++checks;
        fs::path resolved;
        require(player::resolve_player_data_path(request.output_directory / "Data", "C:/outside.bin", resolved).status == Status::UnsafePath &&
            player::load_player_manifest("PlayerManifest.json", unchanged).status == Status::UnsafePath, "Absolute data and implicit CWD paths rejected"); ++checks;
        auto modified = manifest; modified.engine_version = "99.0.0";
        require(player::validate_player_manifest(modified).status == Status::VersionMismatch, "Engine version rejection"); ++checks;
        modified = manifest; ++modified.script_api_version;
        require(player::validate_player_manifest(modified).status == Status::ScriptVersionMismatch, "Script API rejection"); ++checks;
        modified = manifest; modified.format_version = 999;
        require(player::validate_player_manifest(modified).status == Status::VersionMismatch, "Format version rejection"); ++checks;
        modified = manifest; modified.files[0].relative_path = "../escape";
        require(player::validate_player_manifest(modified).status == Status::UnsafePath, "Manifest traversal"); ++checks;
        modified = manifest; modified.resources.push_back(modified.resources[0]);
        require(!player::validate_player_manifest(modified).success(), "Duplicate resource UUID"); ++checks;
        modified = manifest; modified.resources[0].dependencies.push_back("missing-uuid");
        require(player::validate_player_manifest(modified).status == Status::InvalidDependencies, "Missing dependency index"); ++checks;
        auto wrong = request; wrong.output_directory = r.project.assets_root / "Build";
        require(run(wrong).result.status == Status::UnsafePath, "Output under Assets"); ++checks;
        require(run(request).result.status == Status::UnsafePath && fs::exists(request.output_directory / "PlayerManifest.json"), "Existing output must not be overwritten"); ++checks;
        wrong = request; wrong.output_directory = root / "Stale"; ++wrong.dependencies.request_generation;
        require(run(wrong).result.status == Status::InvalidDependencies && !fs::exists(wrong.output_directory), "Expired dependency report"); ++checks;
        wrong = request; wrong.output_directory = root / "Cancelled";
        std::stop_source stop; stop.request_stop();
        require(build::PlayerDataBuilder::build(wrong, stop.get_token()).result.status == Status::Cancelled && !fs::exists(wrong.output_directory), "Cancelled publication"); ++checks;
        // V2 Scene loader is driven by the Manifest index, not original .nproject/CWD.
        const auto relocated = root / "Relocated"; fs::rename(request.output_directory, relocated);
        player::PlayerRuntimeContext context; context.content_root = relocated; context.data_root = relocated / "Data";
        context.scene_mode = true; context.project_uuid = manifest.project_uuid; context.startup_scene_uuid = manifest.startup_scene_uuid;
        context.product_name = manifest.product_name;
        context.packaged_manifest = manifest;
        // Hide the complete authoring tree, including Library, while resolving the relocated package.
        const auto hidden_project = root / "HiddenAuthoring";
        fs::rename(r.project.project_root, hidden_project);
        fs::path resolved_scene;
        for (const auto& scene : manifest.scenes) {
            require(player::resolve_player_scene_path(context, scene.asset_uuid, resolved_scene).success() &&
                resolved_scene == relocated / "Data" / scene.relative_path && fs::is_regular_file(resolved_scene),
                "Detached package must resolve both enabled Scene UUIDs");
        }
        auto unlisted_b = context;
        unlisted_b.packaged_manifest->scenes.pop_back(); // B file/resource stays in the package.
        unlisted_b.scenes = {{"second", "unused.scene", true}}; // Projection cannot grant v2 permission.
        require(player::resolve_player_scene_path(unlisted_b, "second", resolved_scene).status == player::PlayerStartupStatus::SceneUnavailable,
            "An indexed v2 Scene outside the manifest allowlist must not resolve"); ++checks;
        const auto previous_path = resolved_scene;
        for (const auto& rejected : {std::string("unused"), std::string("not-packaged"), std::string("中文对象"),
                core::path_to_utf8(resolved_scene), core::path_to_utf8(manifest.scenes[1].relative_path)}) {
            require(player::resolve_player_scene_path(context, rejected, resolved_scene).status == player::PlayerStartupStatus::SceneUnavailable &&
                resolved_scene == previous_path, "Only enabled package UUIDs may resolve; names/paths must fail atomically");
        }
        Log::init(root / "User/Logs", "PlayerDataBuilderTests", false);
        { player::PlayerSceneSession session; const auto loaded = session.load(context, root / "User");
            require(loaded.success() && session.object_count() == 1, "Relocated package failed to load: " + loaded.message);
            require(session.render_scene().display_settings()==scene::ViewDisplaySettings{scene::ToneMapping::FilmicFit,2.5f},"Player lost authoring exposure/tone mapping"); }
        Log::shutdown(); ++checks;
        fs::rename(hidden_project, r.project.project_root);
        require(read(second_source) == second_document.dump(2), "Authoring Scene B was modified"); ++checks;
        const auto scene_file = relocated / "Data" / manifest.scenes[0].relative_path;
        auto data = read(scene_file); data[0] = '['; bytes(scene_file, data);
        require(player::verify_player_data(manifest, relocated / "Data").status == Status::IntegrityMismatch, "Same-size file tampering"); ++checks;
        fs::remove(scene_file);
        require(player::verify_player_data(manifest, relocated / "Data").status == Status::MissingFile, "Missing package file"); ++checks;
        // Compile a REAL project DLL against the current ScriptCore, then package its exact publisher outputs.
        const auto script = r.project.assets_root / "Scripts/Player.cs";
        bytes(script, "using SenTwin.ScriptCore; [ScriptTypeId(\"test.packaged\")] public class Player : SenTwinBehaviour {}\n");
        entry(r.asset_registry, "script-source", assets::AssetType::CSharpScript, "Scripts/Player.cs");
        const auto installed_core = request.editor_installation_root / "Managed/SenTwin.ScriptCore.dll";
        fs::create_directories(installed_core.parent_path()); fs::copy_file(script_core, installed_core);
        const auto assemblies = r.project.library_root / "ScriptAssemblies";
        json(root / "compile.json", {{"projectUuid", r.project.project_uuid}, {"projectRoot", core::path_to_utf8(r.project.project_root)},
            {"sources", Json::array({{{"assetUuid", "script-source"}, {"path", core::path_to_utf8(script)}}})},
            {"scriptCoreAssemblyPath", core::path_to_utf8(installed_core)}, {"outputDirectory", core::path_to_utf8(assemblies)}, {"requestGeneration", 1}, {"buildConfiguration", "Debug"}});
        compile(dotnet, compiler, root / "compile.json");
        request.output_directory = root / "WithScripts";
        request.project_generation = 4;
        request.scripts = {r.project.project_uuid, 4, 1, assemblies / "ProjectScripts.dll", assemblies / "ScriptManifest.json", {}, true, false};
        // Host requests the 10.0.0 baseline; the packaged private runtime may
        // be a newer compatible patch and its directory must use that version.
        request.dotnet_runtime_version = "10.0.9";
        request.runtime_files.push_back({installed_core, "Managed/SenTwin.ScriptCore.dll"});
        // Runtime support fixtures only test package integrity/layout, not execution of the VM.
        for (const auto* path : {"Managed/SenTwin.ScriptHost.dll", "DotNet/host/fxr/10.0.9/hostfxr.dll"}) {
            bytes(request.editor_installation_root / path, "runtime-support-fixture");
            request.runtime_files.push_back({request.editor_installation_root / path, path});
        }
        const auto config = request.editor_installation_root / "Managed/SenTwin.ScriptHost.runtimeconfig.json";
        json(config, {{"runtimeOptions", {{"framework", {{"version", "10.0.0"}}}}}});
        request.runtime_files.push_back({config, "Managed/SenTwin.ScriptHost.runtimeconfig.json"});
        auto script_scene = second_document;
        script_scene["game_objects"][0]["components"].push_back({{"type", "Script"}, {"script_asset_uuid", "script-source"}, {"script_type_id", "test.packaged"}});
        json(second_source, script_scene);
        entry(r.artifact_registry, "script-assembly:" + r.project.project_uuid,
            assets::AssetType::ScriptAssembly, "ScriptAssemblies/ProjectScripts.dll");
        recollect(request);
        request.include_script_pdb = true;
        built = run(request);
        require(built.success() && built.manifest.scripts.enabled && fs::exists(request.output_directory / "Data/Managed/ProjectScripts.pdb"),
            "Real published DLL/PDB package: " + built.result.message); ++checks;
        auto incompatible_runtime = request;
        incompatible_runtime.output_directory = root / "IncompatibleRuntime";
        incompatible_runtime.dotnet_runtime_version = "11.0.0";
        require(run(incompatible_runtime).result.status == Status::ScriptVersionMismatch,
            "Incompatible private runtime must be rejected"); ++checks;
        auto changed = request; changed.output_directory = root / "CompileFailed"; changed.scripts.latest_failed = true;
        require(run(changed).result.status == Status::ScriptCompileFailed && !fs::exists(changed.output_directory), "Compile failure blocks old DLL"); ++checks;
        changed = request; changed.output_directory = root / "CompilePending"; changed.script_compile_pending = true;
        require(run(changed).result.status == Status::ScriptCompileFailed, "Pending compilation"); ++checks;
        changed = request; changed.output_directory = root / "WrongGeneration"; ++changed.scripts.compile_generation;
        require(run(changed).result.status == Status::ScriptVersionMismatch, "Script generation mismatch"); ++checks;
        bytes(script, read(script) + "// changed source\n");
        changed = request; changed.output_directory = root / "SourceChanged";
        require(run(changed).result.status == Status::ScriptStale && !fs::exists(changed.output_directory), "Changed source blocks stale DLL"); ++checks;
        bytes(script, "using SenTwin.ScriptCore; [ScriptTypeId(\"test.packaged\")] public class Player : SenTwinBehaviour {}\n");
        auto script_manifest = Json::parse(read(request.scripts.manifest_path));
        auto bad_manifest = script_manifest; bad_manifest["scriptApiVersion"] = 999;
        json(request.scripts.manifest_path, bad_manifest);
        changed.output_directory = root / "WrongScriptAPI";
        require(run(changed).result.status == Status::ScriptVersionMismatch, "Published script API mismatch"); ++checks;
        json(request.scripts.manifest_path, script_manifest);
        const auto assembly_bytes = read(request.scripts.assembly_path);
        auto altered = assembly_bytes; altered[0] = 'X'; bytes(request.scripts.assembly_path, altered);
        changed = request; changed.output_directory = root / "WrongDLL";
        require(run(changed).result.status == Status::ScriptStale && !fs::exists(changed.output_directory), "Altered DLL blocked"); ++checks;
        bytes(request.scripts.assembly_path, assembly_bytes);
        const auto api_bytes = read(installed_core); bytes(installed_core, api_bytes + "changed");
        changed = request; changed.output_directory = root / "WrongCore";
        require(run(changed).result.status == Status::ScriptVersionMismatch, "Exact ScriptCore provenance"); ++checks;
        bytes(installed_core, api_bytes);
        for (const auto& file : fs::directory_iterator(root)) require(!file.path().filename().wstring().starts_with(L".sentwin-player-"), "Failed build left staging files"); ++checks;
        fs::remove_all(root); // Unique, test-owned absolute fixture directory only.
        std::cout << "PlayerDataBuilder: " << checks << " checks passed\n"; return 0;
    } catch (const std::exception& e) {
        Log::shutdown(); std::cerr << "PlayerDataBuilder failed after " << checks << " checks: " << e.what() << '\n';
        std::error_code ec; fs::remove_all(root, ec); return 1;
    }
}
