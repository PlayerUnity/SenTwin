#pragma once
#define SENTWIN_SCENE_PREPARATION_FIXTURE_ONLY
#include "PlayerScenePreparationTests.cpp"
#include "scene/MeshRendererComponent.h"
#include "scene/UIInputFieldSerialization.h"
#include "scene/UICanvasComponent.h"
#include "scene/TransformComponent.h"
#include "assets/artifact/ModelArtifact.h"
#include "assets/artifact/ModelContainerArtifact.h"
#include "runtime/SceneCameraQuery.h"
#include "input/InputSystem.h"
namespace {
struct SwitchFixture : Fixture {
    SwitchFixture(bool environment = false) {
        auto& manifest = *context.packaged_manifest;
        std::erase_if(manifest.resources, [](const auto& row) { return row.asset_uuid == "b-texture"; });
        fs::remove(context.data_root / "Artifacts/B.texture");
        Json transform{{"type","Transform"},{"position",{0,0,0}},{"rotation",{0,0,0}},{"scale",{1,1,1}}};
        a["game_objects"][0]["id"]="camera-a";a["game_objects"][0]["components"][0]["position"]={0,0,5};
        a["game_objects"].push_back({{"id","shared-body"},{"name","Shared Cube"},{"parent_id",""},{"components",Json::array({transform,
            {{"type","MeshRenderer"},{"mesh_ref",{{"uuid","mesh:primitive:cube"}}},{"material_ref",{{"uuid","material:default"}}}},
            {{"type","BoxCollider"}},{{"type","Rigidbody"},{"use_gravity",false}}})}});
        a["game_objects"].push_back({{"id","canvas"},{"name","Canvas"},{"parent_id",""},{"components",Json::array({transform,
            {{"type","UICanvas"},{"reference_resolution",{800,600}}}})}});
        a["game_objects"].push_back({{"id","field"},{"name","Field"},{"parent_id","canvas"},{"components",Json::array({transform,
            {{"type","UIRect"},{"anchor_min",{0.5,0.5}},{"anchor_max",{0.5,0.5}},{"size_delta",{200,40}}},
            scene::input_field_to_json({})})}});
        b=a;b["game_objects"][0]["id"]="camera-b";b["game_objects"][0]["components"][0]["position"]={0,1,7};
        b["game_objects"][0]["components"][1]["field_of_view_degrees"]=65.f;
        b["display_settings"]=scene::display_settings_json({scene::ToneMapping::FilmicFit,1.5f});
        manifest.resources.push_back({"mesh:primitive:cube",assets::AssetType::Mesh,PlayerResourceStorage::Builtin,{}});
        manifest.resources.push_back({"material:default",assets::AssetType::Material,PlayerResourceStorage::Builtin,{}});
        for(auto& resource:manifest.resources)if(resource.type==assets::AssetType::Scene && resource.asset_uuid!="scene-c")
            resource.dependencies={"mesh:primitive:cube","material:default"};
        if(environment) {
            auto mesh=std::make_shared<assets::MeshAsset>();mesh->handle.uuid="model-shared-mesh";mesh->name="Shared Triangle";
            mesh->geometry.vertices.positions={{-.5f,-.5f,0},{.5f,-.5f,0},{0,.5f,0}};
            mesh->geometry.vertices.normals={{0,0,1},{0,0,1},{0,0,1}};
            mesh->geometry.vertices.tangents={{1,0,0,1},{1,0,0,1},{1,0,0,1}};
            mesh->geometry.vertices.texcoord0={{0,0},{1,0},{.5f,1}};mesh->geometry.indices={0,1,2};mesh->recalculate_bounds();
            mesh->submeshes={{0,3,0,AssetHandle{"material:default"},mesh->bounds}};
            assets::ModelAsset model;model.handle.uuid="model-shared";model.name="Shared Model";model.root_node=0;
            model.mesh_refs={mesh->handle};model.material_refs={AssetHandle{"material:default"}};
            assets::ModelNode node;node.name="Root";node.mesh_refs={mesh->handle};node.local_bounds=node.hierarchy_bounds=mesh->bounds;
            model.nodes={node};model.bounds=mesh->bounds;assets::ModelContainerPackage packed;std::string error;
            const std::array<std::shared_ptr<assets::MeshAsset>,1> meshes{mesh};
            require(assets::pack_model_container(model,meshes,packed,&error),error);
            require(assets::ModelContainerIndexWriter::write(packed,context.data_root/"Artifacts/Shared.model",&error),error);
            manifest.resources.push_back({model.handle.uuid,assets::AssetType::Model,PlayerResourceStorage::Artifact,"Artifacts/Shared.model",2,{"material:default"}});
            const Json object{{"id","shared-model"},{"name","Shared Model"},{"parent_id",""},{"components",Json::array({transform,{{"type","Model"},{"model_ref",{{"uuid",model.handle.uuid}}}}})}};
            a["game_objects"].push_back(object);b["game_objects"].push_back(object);
            for(auto& resource:manifest.resources)if(resource.asset_uuid=="scene-a"||resource.asset_uuid=="scene-b")resource.dependencies.push_back(model.handle.uuid);
        }
        if(environment)for(int i=0;i<2;++i) {
            const auto id=std::string(i?"env-b":"env-a");
            assets::EnvironmentAsset env;env.handle.uuid=id;env.name=id;env.source_uuid="hdr-"+id;env.source_path="Fixture.hdr";env.source_hash="0123456789abcdef";
            env.settings={4,2,8,32};env.radiance.uuid=id+"-rad";env.diffuse.uuid=id+"-diff";env.specular.uuid=id+"-spec";env.brdf_lut.uuid=id+"-lut";
            assets::LinearPanorama panorama;panorama.width=4;panorama.height=2;panorama.pixels.assign(8,i?glm::vec3(.1f,.2f,1.f):glm::vec3(1.f,.2f,.1f));
            assets::EnvironmentPrepared cooked;std::string error;
            require(assets::precompute_environment(panorama,env,true,cooked,&error),error);
            const auto path=fs::path("Artifacts")/(id+".environment");
            fs::create_directories((context.data_root/path).parent_path());
            require(assets::ModelArtifactWriter::write(cooked.asset,context.data_root/path,&error),error);
            PlayerResourceRecord root{id,assets::AssetType::Environment,PlayerResourceStorage::Artifact,path,1,{}};
            for(const auto& texture:cooked.textures) {
                const auto file=fs::path("Artifacts")/(texture.handle.uuid+".texture");
                require(assets::ModelArtifactWriter::write(texture,context.data_root/file,&error),error);
                manifest.resources.push_back({texture.handle.uuid,assets::AssetType::Texture,PlayerResourceStorage::Artifact,file,assets::kTextureArtifactFormatVersion,{}});
                root.dependencies.push_back(texture.handle.uuid);
            }
            manifest.resources.push_back(root);
            auto settings=scene::read_display_settings(i?b:a);settings.environment.environment_uuid=id;
            (i?b:a)["display_settings"]=scene::display_settings_json(settings);
            for(auto& resource:manifest.resources)if(resource.asset_uuid==(i?"scene-b":"scene-a"))resource.dependencies.push_back(id);
        }
        write(context.data_root/"A.scene",a.dump());write(context.data_root/"B.scene",b.dump());
        refresh();
    }
    void refresh() {
        auto& manifest=*context.packaged_manifest;manifest.files.clear();
        for(const auto& resource:manifest.resources)if(resource.storage!=PlayerResourceStorage::Builtin) add_file(resource.relative_path);
        require(validate_player_manifest(manifest).success(),"Switch manifest");
    }
    void add_file(const fs::path& relative) {
        auto& files=context.packaged_manifest->files;
        std::string digest;const auto file=context.data_root/relative;
        require(player_file_sha256(file,digest).success(),"Switch checksum");
        files.push_back({relative,fs::file_size(file),digest});
    }
};
struct SwitchBackend : input::IPlatformInputBackend {
    input::InputDeviceState state;bool locked=false,captured=false;
    void begin_frame()override{state.begin_frame();}void end_frame()override{state.end_frame();}
    void poll_platform_input()override{}void reset()override{state.reset();}
    input::InputDeviceState snapshot()const override{return state;}
    bool set_cursor_capture(input::CursorCaptureMode mode)override{locked=mode==input::CursorCaptureMode::Locked;return true;}
    input::CursorCaptureMode cursor_capture()const noexcept override{return locked?input::CursorCaptureMode::Locked:input::CursorCaptureMode::Free;}
    bool set_cursor_locked(bool value)override{locked=value;return true;}
    bool set_editor_mouse_capture(bool value)override{captured=value;return true;}
    bool cursor_locked()const noexcept override{return locked;}bool editor_mouse_capture()const noexcept override{return captured;}
};
void boundary(PlayerSceneSession& session,core::ResourceCommitBudget& budget,uint64_t frame,const std::function<void()>& retire={}) {
    core::CommitFrameBinding binding(budget,frame);session.advance_scene_switch_at_frame_boundary(retire);
}
void wait_prepared(PlayerSceneSession& session,const char* target,Gate& gate,unsigned finished) {
    const auto result=session.request_scene_switch(target);require(result.request_id.value!=0,"Scene request ID");gate.wait_finished(finished);
}
}
