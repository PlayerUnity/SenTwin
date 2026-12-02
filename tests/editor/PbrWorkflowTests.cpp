#include "editor/EnvironmentImportCoordinator.h"
#include "editor/MaterialAssetEditCoordinator.h"
#include "editor/preview/MaterialPreviewProfile.h"
#include "assets/AssetManager.h"
#include "assets/AssetUuid.h"
#include "assets/MaterialAssetSerializer.h"
#include "assets/registry/AssetRegistryScanner.h"
#include "core/Log.h"
#include "scene/Scene.h"
#include "scene/MeshRendererComponent.h"
#include "scene/ModelInstance.h"
#include "scene/ModelComponent.h"
#include <fstream>
#include <thread>
#include <iostream>
#include <source_location>
using namespace sentwin;
namespace {
void check(bool value,std::source_location l=std::source_location::current()){if(!value)throw std::runtime_error("PBR workflow line "+std::to_string(l.line()));}
void write_hdr(const std::filesystem::path& p,bool valid=true) {
    std::filesystem::create_directories(p.parent_path());std::ofstream out(p,std::ios::binary);
    if(!valid){out<<"broken HDR";return;}
    out<<"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 4\n";
    const unsigned char px[]{128,64,32,131};for(int i=0;i<8;++i)out.write(reinterpret_cast<const char*>(px),4);
}
}
int main() try {
    const auto root=std::filesystem::temp_directory_path()/("SenTwin-PBR-workflow-"+generate_asset_uuid());
    auto project=core::ProjectContext::legacy_development(root,"PBR Workflow",generate_asset_uuid());check(project.ensure_writable_directories());Log::init(project.logs_root);
    const auto hdr=project.assets_root/"studio.hdr";write_hdr(hdr);assets::AssetRegistryEntry source;std::string error;
    check(assets::read_texture_source_entry(hdr,project.assets_root,source,&error));
    Scene scene;scene.set_project_context(project);scene.initialize_asset_manager();scene.initialize_asset_registry();scene.initialize_artifact_registry();auto& manager=scene.asset_manager();
    manager.mark_first_interactive_frame();manager.set_registry_operation_token(77);
    editor::EnvironmentImportCoordinator imports;
    auto settle=[&]{const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
        while(imports.busy()){manager.pump_registry_maintenance(77);imports.pump(manager,77);check(std::chrono::steady_clock::now()<deadline);std::this_thread::yield();}};
    imports.request(source,{4,2,8,32});settle();
    if(!imports.error().empty())std::cerr<<imports.error()<<'\n';check(imports.state()==editor::EnvironmentImportCoordinator::State::Ready);
    const auto id=imports.environment_uuid();check(manager.artifact_registry().find_by_uuid(id));
    check(manager.persistent_artifact_registry().dependencies(id).size()==4);
    const auto original_generation=manager.artifact_registry_generation();
    write_hdr(hdr,false);imports.request(source,{4,2,8,32});settle();check(imports.state()==editor::EnvironmentImportCoordinator::State::Failed);
    const auto attempts=imports.attempts();for(int i=0;i<2000;++i)imports.pump(manager,77);
    check(imports.attempts()==attempts&&manager.artifact_registry_generation()==original_generation);
    write_hdr(hdr);imports.retry();settle();check(imports.state()==editor::EnvironmentImportCoordinator::State::Ready&&imports.environment_uuid()==id);
    imports.request(source,{4,2,8,32});imports.pump(manager,77);imports.cancel();check(!imports.busy());imports.reset();
    imports.request(source,{4,2,8,32});imports.pump(manager,77);imports.pump(manager,78);check(imports.state()==editor::EnvironmentImportCoordinator::State::Idle);
    // One shared asset draft, no Scene command/revision or implicit clone.
    ::MaterialAsset authored;authored.handle.uuid=generate_asset_uuid();authored.name="HDR";
    const auto file=project.assets_root/"HDR.mat";check(MaterialAssetSerializer::save(authored,file));manager.register_material_asset(authored);
    std::vector<GameObjectId> objects;
    for(int i=0;i<2;++i){auto o=scene.make_game_object_snapshot(GameObjectSnapshotKind::Primitive);o.primitive->material_ref=authored.handle;
        check(scene.restore_game_object_snapshot(o));objects.push_back(o.id);}
    const auto fingerprint=scene.content_generation();
    editor::MaterialAssetEditCoordinator edits;unsigned saves=0;bool fail=false;
    const auto save=[&](bool,std::string& diagnostic){++saves;if(fail){diagnostic="read-only";return false;}return MaterialAssetSerializer::save(authored,file,&diagnostic);};
    editor::AssetInspectorMaterialEdit edit;edit.value=authored;edit.activated_control=10;check(edits.apply(edit,authored,save,error));
    edit.activated_control=0;edit.changed=true;edit.changed_control=10;edit.value.emissive_color={1,.25f,.125f};edit.value.emissive_intensity=8;
    check(edits.apply(edit,authored,save,error)&&saves==0);manager.register_material_asset(authored);scene.publish_material_updates();
    for(const auto& object:objects){const auto* renderer=scene.game_object(object)->component<MeshRendererComponent>();
        check(renderer&&renderer->material_ref().asset&&material_surface_data(*renderer->material_ref().asset).emissive==glm::vec3(8,2,1));}
    check(scene.content_generation()==fingerprint);
    edit.cancel=true;edit.cancel_control=10;check(edits.apply(edit,authored,save,error)&&authored.emissive_intensity==0);
    manager.register_material_asset(authored);scene.publish_material_updates();
    for(const auto& object:objects)check(scene.game_object(object)->component<MeshRendererComponent>()->material_ref().asset->emissive_intensity==0);
    edit={};edit.value=authored;edit.activated_control=10;edit.changed=true;edit.changed_control=10;edit.value.emissive_intensity=8;edit.commit=true;edit.commit_control=10;
    fail=true;check(!edits.apply(edit,authored,save,error)&&edits.find(authored.handle.uuid));
    ::MaterialAsset disk;check(MaterialAssetSerializer::load(file,disk)&&disk.emissive_intensity==0);
    fail=false;edit.changed=false;edit.activated_control=0;edit.explicit_save=true;check(edits.apply(edit,authored,save,error));
    check(MaterialAssetSerializer::load(file,disk)&&disk.emissive_intensity==8&&disk.handle==authored.handle);
    const auto shared_before=manager.register_material_asset(authored);
    const auto saves_before=saves;
    unsigned strength_commits=0;
    for(const uint32_t control:{11u,12u}) {
        editor::AssetInspectorMaterialEdit strength;strength.value=authored;strength.activated_control=control;
        check(edits.apply(strength,authored,save,error));
        strength.activated_control=0;strength.changed=true;strength.changed_control=control;
        if(control==11)strength.value.normal_scale=2;else strength.value.occlusion_strength=.25f;
        check(edits.apply(strength,authored,save,error)&&saves==saves_before+strength_commits);
        manager.register_material_asset(authored);scene.publish_material_updates();
        for(const auto& object:objects) {
            const auto* mesh=scene.game_object(object)->component<MeshRendererComponent>();
            check(mesh&&mesh->material_ref().asset==shared_before&&mesh->material_ref().asset->normal_scale==authored.normal_scale&&
                mesh->material_ref().asset->occlusion_strength==authored.occlusion_strength);
        }
        strength.commit=true;strength.commit_control=control;
        ++strength_commits;
        check(edits.apply(strength,authored,save,error)&&saves==saves_before+strength_commits);
    }
    check(scene.content_generation()==fingerprint&&MaterialAssetSerializer::load(file,disk)&&
        disk.handle==authored.handle&&disk.normal_scale==2&&disk.occlusion_strength==.25f);
    const auto owner=scene.create_game_object("Imported Model override").id();
    auto model=std::make_shared<assets::ModelAsset>();model->handle.uuid="model:history";model->name="Model";model->root_node=0;
    model->bounds=Aabb(glm::vec3(-1),glm::vec3(1));
    assets::ModelNode node;node.name="Root";node.source_node_path="/root";node.local_bounds=model->bounds;node.mesh_refs={{"mesh:history"}};
    model->nodes={node};model->mesh_refs=node.mesh_refs;
    auto imported=std::make_shared<assets::MaterialAsset>();imported->handle.uuid="imported:original";
    model->material_refs={imported->handle};
    auto geometry=std::make_shared<assets::MeshRenderMetadata>();geometry->handle=node.mesh_refs[0];
    assets::SubMesh mesh;mesh.index_count=3;mesh.material_ref=imported->handle;geometry->submeshes={mesh};
    ModelInstanceCreateInfo info;info.model=model;info.game_object_id=owner;info.materials={imported};info.source_materials.emplace(imported->handle.uuid,*imported);
    info.meshes.emplace(geometry->handle.uuid,ModelInstanceMeshBinding{geometry->handle,geometry,"history-geometry"});
    auto* instance=scene.create_model_instance(info,&error);check(instance!=nullptr);
    const auto slot=instance->material_slots().at(0).id;
    auto* model_component=scene.game_object(owner)->component<ModelComponent>();check(model_component!=nullptr);
    model_component->set_material_override(slot,authored.handle.uuid);
    check(scene.resolve_model_material_bindings(owner));
    const auto locked_scene=scene.content_generation();
    auto apply=[&](const auto& e){
        check(edits.apply(e,authored,save,error));
        check(manager.register_material_asset(authored)==shared_before);scene.publish_material_updates();
    };
    auto history=[&](editor::MaterialHistoryAction action){
        editor::AssetInspectorMaterialEdit e;e.value=authored;e.history_action=action;e.history_revision=edits.history(authored.handle.uuid).revision;apply(e);
    };
    auto textured=authored;textured.material.base_color={.1f,.3f,.6f};
    assets::MaterialTextureBinding missing;missing.texture_ref.uuid="texture:history-missing";missing.texcoord_set=1;missing.uv_transform[2][0]=.2f;
    textured.textures={missing};
    editor::AssetInspectorMaterialEdit texture;texture.value=textured;texture.changed=texture.commit=true;
    texture.activated_control=texture.changed_control=texture.commit_control=100;apply(texture);
    texture.value=authored;texture.value.textures.clear();apply(texture);
    const auto preview_generation=manager.material_content_generation(authored.handle.uuid);
    history(editor::MaterialHistoryAction::Undo);
    check(instance->material(0,"mesh:history",0,imported->handle).base_color_texture_ref==missing.texture_ref&&
        scene.game_object(owner)->component<ModelComponent>()->material_overrides().at(slot)==authored.handle.uuid);
    for(const auto& object:objects) {
        const auto& reference=scene.game_object(object)->component<MeshRendererComponent>()->material_ref();
        check(reference.handle==authored.handle&&reference.asset==shared_before&&reference.asset->textures==textured.textures);
    }
    check(manager.material_content_generation(authored.handle.uuid)>preview_generation);
    history(editor::MaterialHistoryAction::Redo);
    check(!instance->material(0,"mesh:history",0,imported->handle).base_color_texture_ref.valid()&&
          scene.content_generation()==locked_scene&&manager.material_content_generation(authored.handle.uuid)>preview_generation+1);
    scene.cleanup();Log::shutdown();std::cout<<"PBR environment import/retry/cancel/scope, HDR shared Preview/Cancel/save failure passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';Log::shutdown();return 1;}
