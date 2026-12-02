#include "build/PlayerBuildService.h"
#include "assets/AssetLoadJob.h"
#include "assets/AssetUuid.h"
#include "assets/import/AssimpMeshImporter.h"
#include "assets/import/ModelImportTransaction.h"
#include "assets/model/MeshRenderMetadata.h"
#include "assets/registry/AssetRegistryScanner.h"
#include "assets/MaterialAssetSerializer.h"
#include "editor/MaterialAssetCreationService.h"
#include "editor/MaterialAssetEditCoordinator.h"
#include "core/ProjectDescriptor.h"
#include "core/Utf8Path.h"
#include "core/Log.h"
#include "player/PlayerSceneSession.h"
#include "scene/Scene.h"
#include "scene/ModelComponent.h"
#include "BuildVersion.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <thread>
#include <array>

namespace {
namespace fs = std::filesystem;
using namespace sentwin;
using Json = nlohmann::json;
void require(bool ok, const std::string& message) { if (!ok) throw std::runtime_error(message); }
void write(const fs::path& path, const std::string& value) {
    fs::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary); stream << value;
    require(bool(stream), "Fixture write failed");
}
std::string read_bytes(const fs::path& path) {
    std::ifstream stream(path,std::ios::binary);require(bool(stream),"Cannot read fixture bytes");
    return {std::istreambuf_iterator<char>(stream),{}};
}
void entry(assets::AssetRegistry& registry, const AssetHandle& handle, assets::AssetType type, const fs::path& path) {
    assets::AssetRegistryEntry e; e.handle=handle; e.type=type; e.relative_path=path;
    require(registry.register_asset(e)==assets::AssetRegistrationResult::Added, "Registry identity conflict");
}
// Same CPU publication inputs as the renderer; no GPU objects or test-only slot IDs.
std::unique_ptr<ModelInstance> load_model(const AssetHandle& model,
    const std::map<std::string,fs::path>& paths) {
    assets::CpuAssetCache cache; assets::AssetLoadJob job; std::string error;
    assets::ModelAssetLoadRequest request; request.model_uuid=model.uuid;
    request.model_artifact_path=paths.at(model.uuid); request.artifact_paths=paths;
    require(bool(job.start_model(cache,std::move(request),&error)),error);
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);
    while(!job.result_ready() && std::chrono::steady_clock::now()<deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    require(job.result_ready(),"Model CPU publication timeout");
    auto loaded=job.take_result(); require(loaded && loaded->error.empty(),loaded?loaded->error:"No CPU result");
    ModelInstanceCreateInfo info; info.model=loaded->model; info.materials=loaded->materials;
    info.source_materials=loaded->source_materials;
    for(const auto& mesh:loaded->meshes) {
        const auto& key=loaded->mesh_keys.at(mesh->handle.uuid);
        info.meshes.emplace(mesh->handle.uuid,ModelInstanceMeshBinding{mesh->handle,
            assets::make_mesh_render_metadata(*mesh),std::to_string(key.artifact_format_version)+":"+key.content_hash});
    }
    auto result=ModelInstance::create(std::move(info),&error); require(bool(result),error); return result;
}
}

int wmain(int argc,wchar_t** argv) {
    if(argc!=5) return 2;
    const fs::path build_root=fs::absolute(argv[1]), player_root=fs::absolute(argv[2]), managed_root=fs::absolute(argv[3]);
    const fs::path dotnet=fs::absolute(argv[4]);
    // Keep .NET runtime staging paths within Windows' supported package path budget.
    const auto root=fs::temp_directory_path()/("mi-"+generate_asset_uuid().substr(0,8));
    try {
        require(!fs::exists(root),"Output already exists");
        fs::create_directories(root);
        Log::init(root/"logs","SenTwinMaterialIntegration",false);
        build::PlayerBuildRequest request; request.build_generation=1;
        auto& data=request.data; auto& dep=data.dependency_request;
        dep.project=core::ProjectContext::legacy_development(root/"Project","SenTwin Material Acceptance",generate_asset_uuid());
        dep.project.project_file=dep.project.project_root/"MaterialWorkflow.project";
        require(dep.project.ensure_writable_directories(),"Project directories");
        core::ProjectDescriptor descriptor; descriptor.project_uuid=dep.project.project_uuid;
        descriptor.project_name=dep.project.project_name; descriptor.engine_version=build::EngineVersion;
        require(core::ProjectDescriptorSerializer::save(dep.project.project_file,descriptor),"Project descriptor");

        // Real .mat creation and edit protocol, not handwritten material JSON.
        auto created=editor::create_material_asset_file(dep.project,dep.project.assets_root);
        require(created.success() && created.asset.has_value(),created.diagnostic);
        auto material=*created.asset; const auto original_uuid=material.handle.uuid;
        const auto texture_uuid=generate_asset_uuid(), normal_uuid=generate_asset_uuid(), unused_uuid=generate_asset_uuid();
        auto texture=[&](const std::string& uuid,bool normal) {
            assets::TextureAsset t; t.handle.uuid=uuid; t.name=normal?"Flat Normal":"Checker";
            t.width=t.height=2; t.format=normal?assets::PixelFormat::Rgba8Unorm:assets::PixelFormat::Rgba8Srgb;
            t.usage=normal?assets::TextureUsage::Normal:assets::TextureUsage::Color;
            t.color_space=normal?assets::ColorSpace::Linear:assets::ColorSpace::Srgb;
            t.mip_levels={{2,2,1,0,0,0,16}};
            for(int i=0;i<4;++i) for(auto v: normal?std::array<unsigned char,4>{128,128,255,255}:
                    (i%3?std::array<unsigned char,4>{30,180,220,255}:std::array<unsigned char,4>{240,120,30,255}))
                t.data.push_back(std::byte{v});
            return t;
        };
        const auto color=texture(texture_uuid,false), normal=texture(normal_uuid,true), unused=texture(unused_uuid,false);
        material.material.base_color={.65f,.8f,1.f}; material.material.metallic=.25f; material.material.roughness=.6f;
        material.use_vertex_colors=false;
        material.textures={{assets::MaterialTextureSemantic::BaseColor,AssetHandle{texture_uuid}},
            {assets::MaterialTextureSemantic::Normal,AssetHandle{normal_uuid}}};
        editor::MaterialAssetEditCoordinator edits; auto current=*created.asset;
        auto material_path=created.path;
        editor::AssetInspectorMaterialEdit edit; edit.value=material; edit.changed=true;
        edit.activated_control=edit.changed_control=1; std::string error; int saves=0;
        std::string initial;
        require(MaterialAssetSerializer::load_edit_source(material_path,current,initial,&error)&&edits.remember_source(original_uuid,initial),error);
        const auto save=[&](bool,std::string& e) {
            ++saves;
            std::string latest; const auto* prior=edits.source_version(original_uuid);require(prior!=nullptr,"Missing save anchor");
            const auto result=MaterialAssetSerializer::save_edit_source(current,material_path,*prior,edits.source_version_limit(original_uuid),latest);
            e=result.diagnostic;
            using Status=MaterialAssetSerializer::SaveStatus;
            if(result.status==Status::ExternalConflict)edits.source_conflict(original_uuid,e);
            if(!result.success())return false;
            edits.note_saved_value(current);
            if(latest!=*prior)require(edits.remember_source(original_uuid,latest),"Could not update saved anchor");
            return true;
        };
        require(edits.apply(edit,current,save,error) && saves==0,"Continuous preview wrote disk");
        ::MaterialAsset disk; require(MaterialAssetSerializer::load(created.path,disk) &&
            !MaterialAssetSerializer::same_content(current,disk),"Draft leaked to disk");
        edit.changed=false;edit.activated_control=edit.changed_control=0;edit.commit=true;edit.commit_control=1;
        require(edits.apply(edit,current,save,error) && saves==1,error);
        require(MaterialAssetSerializer::load(created.path,disk) && MaterialAssetSerializer::same_content(current,disk) &&
            disk.handle.uuid==original_uuid,"Material reopen/identity");
        const auto replay=[&](editor::MaterialHistoryAction action) {
            editor::AssetInspectorMaterialEdit intent;intent.value=current;intent.history_action=action;
            intent.history_revision=edits.history(original_uuid).revision;return edits.apply(intent,current,save,error);
        };
        const auto roughness=[&](float value) {
            editor::AssetInspectorMaterialEdit intent;intent.value=current;intent.value.material.roughness=value;
            intent.changed=intent.commit=true;intent.activated_control=intent.changed_control=intent.commit_control=4;
            return edits.apply(intent,current,save,error);
        };
        const auto permissions=fs::status(material_path).permissions();
        const auto saved_before_failure=read_bytes(material_path);
        fs::permissions(material_path,fs::perms::owner_read);
        const bool failed=!roughness(.76f);
        const bool pending=edits.has_pending()&&current.material.roughness==.76f;
        const bool restored=replay(editor::MaterialHistoryAction::Undo);
        fs::permissions(material_path,permissions);
        require(failed&&pending&&restored&&!edits.has_pending()&&read_bytes(material_path)==saved_before_failure,
            "Failed save/Undo back to saved value changed disk or lost pending state");
        for(int i=0;i<6;++i) {
            require(replay(editor::MaterialHistoryAction::Redo)&&current.material.roughness==.76f,error);
            require(replay(editor::MaterialHistoryAction::Undo)&&current.material.roughness==.6f,error);
        }
        require(read_bytes(material_path)==saved_before_failure,"Rapid synchronous replay left a stale disk value");
        auto external=current;external.material.roughness=.56f;
        require(MaterialAssetSerializer::save_atomic(external,material_path).success(),"External fixture rewrite");
        require(!roughness(.82f)&&edits.has_pending()&&edits.find(original_uuid)->source_conflict,"External rewrite did not freeze local draft");
        const auto external_bytes=read_bytes(material_path);
        editor::AssetInspectorMaterialEdit retry;retry.value=current;retry.explicit_save=true;
        require(!edits.apply(retry,current,save,error)&&read_bytes(material_path)==external_bytes,"Frozen draft overwrote external file");
        std::string replacement;
        require(MaterialAssetSerializer::load_edit_source(material_path,current,replacement,&error)&&edits.reload_source(original_uuid,replacement)&&
            current.material.roughness==.56f&&!edits.has_pending()&&!edits.history(original_uuid).undo,"Reload did not adopt disk or clear history");
        const auto moved=dep.project.assets_root/"Moved"/"Material.mat";
        fs::create_directories(moved.parent_path());fs::rename(material_path,moved);
        const auto moved_registry=assets::scan_asset_registry(dep.project.assets_root).registry;
        const auto* moved_entry=moved_registry.find_by_uuid(original_uuid);
        require(moved_entry&&moved_entry->relative_path==moved.lexically_relative(dep.project.assets_root),"Moved material not resolvable by UUID");
        material_path=dep.project.assets_root/moved_entry->relative_path;
        fs::permissions(material_path,fs::perms::owner_read);
        const bool moved_save_failed=!roughness(.36f);
        fs::permissions(material_path,permissions);
        require(moved_save_failed&&edits.has_pending()&&read_bytes(material_path)==external_bytes,"Read-only moved material should preserve disk value");
        retry.value=external;
        require(edits.apply(retry,current,save,error)&&!edits.has_pending()&&current.material.roughness==.36f&&
            replay(editor::MaterialHistoryAction::Undo)&&replay(editor::MaterialHistoryAction::Redo)&&!fs::exists(created.path),
            "Latest retry and history must write resolved UUID path only");
        const auto published_value=current;
        const auto published_bytes=read_bytes(material_path);
        editor::MaterialAssetEditCoordinator reopened_edits;
        require(!reopened_edits.history(original_uuid).undo&&MaterialAssetSerializer::load(material_path,disk)&&
            MaterialAssetSerializer::same_content(published_value,disk),"Fresh project session reload did not read final persisted value");

        // Two real imported source slots, not a single material advertised as multi-slot.
        const auto source=dep.project.assets_root/"TwoSlots.obj";
        write(dep.project.assets_root/"TwoSlots.mtl","newmtl Left\nKd 0.8 0.2 0.2\nnewmtl Right\nKd 0.2 0.8 0.2\n");
        write(source,"mtllib TwoSlots.mtl\no Panel\nv -1 -1 0\nv 0 -1 0\nv 0 1 0\nv -1 1 0\nv 1 -1 0\nv 1 1 0\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nvn 0 0 1\nusemtl Left\nf 1/1/1 2/2/1 3/3/1\nf 1/1/1 3/3/1 4/4/1\nusemtl Right\nf 2/1/1 5/2/1 6/3/1\nf 2/1/1 6/3/1 3/4/1\n");
        assets::MeshImportSettings settings; settings.import_textures=false; settings.max_triangles_per_chunk=1;
        assets::AssimpMeshImporter importer;auto imported=importer.import(source,settings);
        require(imported.success && imported.model,"Production import");
        // Generated runtime pixels are fixture data, published by the same import
        // transaction/ownership metadata as the model (not orphan registry entries).
        imported.textures={std::make_shared<assets::TextureAsset>(color),
            std::make_shared<assets::TextureAsset>(normal),std::make_shared<assets::TextureAsset>(unused)};
        imported.statistics.texture_count=static_cast<uint32_t>(imported.textures.size());
        assets::ModelImportTransaction transaction;assets::ModelImportCommitResult committed;
        require(transaction.commit(source,settings,imported,committed,&error,dep.project.artifact_root(),dep.project.artifact_registry_path()),error);
        assets::PersistentArtifactRegistry artifacts; require(artifacts.load(dep.project.artifact_registry_path(),&error),error);
        std::map<std::string,fs::path> paths;
        for(const auto& [uuid,e]:artifacts.entries()) {
            dep.artifact_dependencies.push_back(e);entry(dep.artifact_registry,AssetHandle{uuid},e.type,e.relative_path);
            paths.emplace(uuid,dep.project.artifact_root()/e.relative_path);
        }
        auto cpu=load_model(imported.model->handle,paths);
        require(cpu->material_slots().size()>=2 && cpu->material_slots().front().bindable,"Two stable imported slots required");
        const auto slot=cpu->material_slots().front().id;
        Scene scene;scene.set_project_context(dep.project);scene.initialize_asset_manager();scene.initialize_asset_registry();
        scene.initialize_artifact_registry();
        auto add=[&](const GameObjectSnapshot& s){require(scene.restore_game_object_snapshot(s),"Restore fixture object");};
        auto camera=scene.make_game_object_snapshot(GameObjectSnapshotKind::Camera);camera.transform.position={0,2,9};
        camera.transform.set_euler_radians({glm::radians(-10.f),0,0});add(camera);
        auto sun=scene.make_game_object_snapshot(GameObjectSnapshotKind::DirectionalLight);sun.directional_light->intensity=.8f;add(sun);
        std::vector<GameObjectId> mesh_ids,model_ids;
        for(int i=0;i<2;++i) {
            auto cube=scene.make_game_object_snapshot(GameObjectSnapshotKind::Primitive);cube.name="Shared Cube "+std::to_string(i);
            cube.transform.position={i?1.5f:-1.5f,-.7f,1};cube.primitive->material_ref=current.handle;
            cube.primitive->material=current.material;add(cube);mesh_ids.push_back(cube.id);
            auto model=scene.make_game_object_snapshot(GameObjectSnapshotKind::Model);model.name="Two Slot Model "+std::to_string(i);
            model.transform.position={i?1.5f:-1.5f,1.3f,0};model.model->model_ref=imported.model->handle;
            if(i==0)model.model->material_overrides.emplace(slot,current.handle.uuid);
            add(model);model_ids.push_back(model.id);
        }
        const auto scene_file=dep.project.assets_root/"MaterialWorkflow.scene";
        require(scene.save_to_file(scene_file),"Scene save"); const AssetHandle scene_id{generate_asset_uuid()};
        write(fs::path(scene_file.wstring()+L".meta"),Json{{"version",1},{"assetType","Scene"},{"uuid",scene_id.uuid}}.dump(2));
        entry(dep.asset_registry,current.handle,assets::AssetType::Material,material_path.lexically_relative(dep.project.assets_root));
        entry(dep.asset_registry,scene_id,assets::AssetType::Scene,scene_file.filename());
        dep.settings.project_uuid=dep.project.project_uuid;dep.settings.product_name="SenTwin Material Acceptance";
        dep.settings.scenes={{scene_id.uuid,"Assets/MaterialWorkflow.scene",true}};dep.settings.startup_scene_uuid=scene_id.uuid;
        write(dep.project.project_root/"ProjectSettings/BuildSettings.json",Json{{"format_version",1},{"project_uuid",dep.project.project_uuid},
            {"target","WindowsX64"},{"product_name",dep.settings.product_name},{"window",{{"width",1280},{"height",720}}},
            {"startup_scene_uuid",scene_id.uuid},{"scenes",Json::array({{{"asset_uuid",scene_id.uuid},{"relative_path","Assets/MaterialWorkflow.scene"},{"enabled",true}}})}}.dump(2));
        Scene reopened;reopened.set_project_context(dep.project);reopened.initialize_asset_manager();
        require(reopened.load_from_file(scene_file),"Scene reopen");
        require(reopened.game_object(model_ids[0])->component<ModelComponent>()->material_overrides().at(slot)==original_uuid &&
            reopened.game_object(model_ids[1])->component<ModelComponent>()->material_overrides().empty(),"Object override isolation after reopen");

        data.output_directory=root/"Player";data.project_generation=1;data.editor_installation_root=build_root/player_root.filename();
        data.hub_installation_root=build_root/"Hub"/player_root.filename();
        request.player_file_roots={player_root};data.runtime_input_roots={player_root,managed_root,dotnet};
        for(const auto& f:fs::directory_iterator(player_root))if(f.is_regular_file() &&
            (f.path().extension()==".dll" || f.path().filename()=="SenTwinPlayer.exe"))request.player_files.push_back({f.path(),f.path().filename()});
        for(const auto& f:fs::recursive_directory_iterator(player_root/"Data"))if(f.is_regular_file())
            data.runtime_files.push_back({f.path(),f.path().lexically_relative(player_root/"Data")});
        for(const auto* name:{"SenTwin.ScriptCore.dll","SenTwin.ScriptHost.dll","SenTwin.ScriptHost.runtimeconfig.json"})
            data.runtime_files.push_back({managed_root/"Managed"/name,fs::path("Managed")/name});
        data.dotnet_runtime_version=SENTWIN_MATERIAL_DOTNET_VERSION;
        request.runtime_directories.push_back({dotnet/"host/fxr"/data.dotnet_runtime_version,fs::path("DotNet/host/fxr")/data.dotnet_runtime_version});
        request.runtime_directories.push_back({dotnet/"shared/Microsoft.NETCore.App"/data.dotnet_runtime_version,fs::path("DotNet/shared/Microsoft.NETCore.App")/data.dotnet_runtime_version});
        for(const auto* name:{"dotnet.exe","LICENSE.txt","ThirdPartyNotices.txt"})if(fs::is_regular_file(dotnet/name))
            data.runtime_files.push_back({dotnet/name,fs::path("DotNet")/name});
        {
            auto changed_during_build=data;
            changed_during_build.output_directory=root/"RacedData";
            changed_during_build.dependencies=build::PlayerDependencyCollector::collect(dep);
            require(changed_during_build.dependencies.complete(),"Race fixture dependency report");
            changed_during_build.phase_changed=[&](build::PlayerDataBuildPhase phase) {
                if(phase!=build::PlayerDataBuildPhase::WritingOutput)return;
                auto rewrite=published_value;rewrite.textures[0].texture_ref.uuid=unused_uuid;
                require(MaterialAssetSerializer::save_atomic(rewrite,material_path).success(),"Inject disk rewrite after collect");
            };
            const auto result=build::PlayerDataBuilder::build(changed_during_build);
            write(material_path,published_bytes);
            require(result.result.status==player::PlayerPackageStatus::IntegrityMismatch&&
                result.result.message.find("Material texture dependencies")!=std::string::npos&&!fs::exists(changed_during_build.output_directory),
                "Build published a Material whose staged texture dependencies changed after collect: "+result.result.message);
        }
        // The Editor rejects this draft before starting a Build. Exercise the
        // worker contract independently: it may only consume persisted files.
        fs::permissions(material_path,fs::perms::owner_read);
        const bool draft_failed=!roughness(.97f);
        fs::permissions(material_path,permissions);
        require(draft_failed&&edits.has_pending()&&current.material.roughness==.97f&&read_bytes(material_path)==published_bytes,
            "Test must have both a newer failed draft and saved source before publishing");
        build::PlayerBuildService service;require(service.start(request),"Build start");
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::minutes(3);
        while(service.busy() && std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(10));
        require(!service.busy(),"Build timeout");auto result=service.try_take_result(dep.project.project_uuid,1);
        if(result && !result->success()) {
            std::cerr<<"Build error path: "<<core::path_to_utf8(result->error_path)<<'\n';
            for(const auto& d:result->preflight.errors)std::cerr<<d.message<<'\n';
        }
        require(result && result->success(),result?result->message:"No build result");

        // Relocate both directories; the original Project, Library and output no longer exist.
        fs::rename(root/"Player",root/"Standalone");fs::rename(root/"Project",root/"Authoring");
        player::PlayerRuntimeContext context;auto status=player::resolve_player_runtime_context(root/"Standalone/SenTwinPlayer.exe",{},context);
        require(status.success() && context.packaged_manifest.has_value(),status.message);
        require(player::verify_player_data(*context.packaged_manifest,context.data_root).success(),"Published hashes");
        for(const auto& file:context.packaged_manifest->files) {
            require(file.relative_path.extension()!=".obj" && file.relative_path.extension()!=".mtl" &&
                file.relative_path.extension()!=".cs","Source-only input leaked into package");
        }
        std::map<std::string,fs::path> packaged_paths; bool found_material=false,found_color=false,found_normal=false;
        for(const auto& resource:context.packaged_manifest->resources) {
            require(resource.asset_uuid!=unused_uuid,"Unreferenced texture was packaged");
            if(resource.storage==player::PlayerResourceStorage::Builtin) {
                require(resource.relative_path.empty(),"Builtin unexpectedly names a disk file");continue;
            }
            require(player::safe_player_relative_path(resource.relative_path),"External resource path");
            if(resource.storage==player::PlayerResourceStorage::Artifact)packaged_paths[resource.asset_uuid]=context.data_root/resource.relative_path;
            if(resource.asset_uuid==original_uuid) {
                found_material=true; require(resource.dependencies.size()==2,"Authored texture dependency closure");
                ::MaterialAsset packed;require(MaterialAssetSerializer::load(context.data_root/resource.relative_path,packed) &&
                    MaterialAssetSerializer::same_content(published_value,packed)&&!MaterialAssetSerializer::same_content(current,packed),"Packaged .mat leaked the draft or lost the persisted value");
            }
            found_color|=resource.asset_uuid==texture_uuid;found_normal|=resource.asset_uuid==normal_uuid;
        }
        require(found_material && found_color && found_normal,"Missing material/texture package dependency");
        player::PlayerSceneSession session;status=session.load(context,root/"user-data");require(status.success(),status.message);
        const auto* first=session.render_scene().game_object(mesh_ids[0])->component<MeshRendererComponent>();
        const auto* second=session.render_scene().game_object(mesh_ids[1])->component<MeshRendererComponent>();
        require(first && second && first->material_ref().asset==second->material_ref().asset && first->material_ref().asset &&
            MaterialAssetSerializer::same_content(*first->material_ref().asset,published_value),"Player shared material identity/content");
        require(session.render_scene().game_object(model_ids[0])->component<ModelComponent>()->material_overrides().at(slot)==original_uuid &&
            session.render_scene().game_object(model_ids[1])->component<ModelComponent>()->material_overrides().empty(),"Player object overrides");
        auto packed_model=load_model(imported.model->handle,packaged_paths);
        require(packed_model->material_slot(slot)!=nullptr,"Stable slot changed in published package");
        packed_model->set_material_overrides({{slot,original_uuid}});
        require(packed_model->publish_material(original_uuid,material_surface_data(published_value,true)),"Packaged model override did not resolve");
        const auto* s=packed_model->material_slot(slot);
        const auto& value=packed_model->material(s->node_index,s->mesh_uuid,s->submesh_index,s->source_material);
        require(value.base_color_texture_ref.uuid==texture_uuid && value.normal_texture_ref.uuid==normal_uuid,"Model texture bindings");
        session.shutdown();
        // Preserve the authoring project's original import provenance for manual reuse.
        // It was unavailable throughout the relocated package's cold-load assertions.
        fs::rename(root/"Authoring",root/"Project");
        write(root/"acceptance.json",Json{{"project",core::path_to_utf8(root/"Project/MaterialWorkflow.project")},
            {"player",core::path_to_utf8(root/"Standalone/SenTwinPlayer.exe")},{"material_uuid",original_uuid},
            {"base_color_uuid",texture_uuid},{"normal_uuid",normal_uuid},{"model_uuid",imported.model->handle.uuid},
            {"source_slot_count",cpu->material_slots().size()},{"save_count",saves},{"persisted_roughness",published_value.material.roughness},
            {"rejected_draft_roughness",current.material.roughness},{"window_tested",false}}.dump(2));
        std::cout<<"MATERIAL_WORKFLOW_PACKAGE "<<core::path_to_utf8(root)<<'\n';
        Log::shutdown();return 0;
    } catch(const std::exception& e) {
        std::cerr<<"Material integration failed: "<<e.what()<<"; evidence="<<core::path_to_utf8(root)<<'\n';
        Log::shutdown();return 1;
    }
}
