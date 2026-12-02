#include "build/PlayerBuildService.h"
#include "core/ProjectDescriptor.h"
#include "core/Utf8Path.h"
#include "core/Log.h"
#include "assets/AssetUuid.h"
#include "BuildVersion.h"
#include "scene/Scene.h"
#include "scene/MeshRendererComponent.h"
#include "assets/MaterialAssetSerializer.h"
#include "assets/import/AssimpMeshImporter.h"
#include "assets/import/ModelImportTransaction.h"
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
}
#include "PbrAcceptanceFixture.h"
#include <cstdlib>
int wmain(int argc, wchar_t** argv) {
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
