#include "editor/InspectorResourceController.h"
#include "editor/InspectorPanel.h"
#include "editor/SetModelReferenceCommand.h"
#include "editor/SetMeshReferenceCommand.h"
#include "editor/SetMaterialReferenceCommand.h"
#include "editor/ModelAssetDrop.h"
#include "editor/ProjectDragPayloads.h"
#include "editor/EditorTheme.h"
#include "editor/EditorI18n.h"
#include "HierarchyTestTarget.h"
#include "scene/MeshRendererComponent.h"
#include "scene/ModelComponent.h"
#include "assets/MaterialAssetSerializer.h"
#include "assets/import/ModelSourceMeta.h"
#include "assets/prefab/PrefabAssetSerializer.h"
#include "scene/GameObjectSubtreeSnapshot.h"
#include "assets/artifact/ModelArtifact.h"
#include "assets/texture/DefaultTextureAssets.h"
#include "core/Utf8Path.h"
#include <fstream>
#include <imgui_internal.h>
#include <cstring>

namespace {
using namespace sentwin::editor;
using namespace sentwin::scene;
void check(bool ok,const char* why) {if(!ok)throw std::runtime_error(why);}
// Controlled host adapter delegates to the real Scene reference lifecycle, not EditorLayer.
struct Target : sentwin::tests::HierarchyTestTarget,ISetModelReferenceCommandTargetResolver,
    ISetMeshReferenceCommandTargetResolver,ISetMaterialReferenceCommandTargetResolver {
    EditorCommandResult validate(const GameObjectId& id,const AssetReferenceSlot& slot,const AssetReferenceValue& value) const {
        const auto r=validate_asset_reference(scene,id,slot,value);return r.success?EditorCommandResult::ok():EditorCommandResult::failed(r.error);
    }
    EditorCommandResult validate_model_reference(const GameObjectId& id,const AssetReferenceSlot& slot,const AssetReferenceValue& value) const override {return validate(id,slot,value);}
    EditorCommandResult validate_mesh_reference(const GameObjectId& id,const AssetReferenceSlot& slot,const AssetReferenceValue& value) const override {return validate(id,slot,value);}
    EditorCommandResult validate_material_reference(const GameObjectId& id,const AssetReferenceSlot& slot,const AssetReferenceValue& value) const override {
        return value.uuid=="material:default"?EditorCommandResult::failed("runtime-only Material"):validate(id,slot,value);
    }
    EditorCommandResult switch_model_reference(const GameObjectId& id,const AssetReferenceSlot& slot,const AssetReferenceValue& value,uint64_t* generation) override {
        if(!scene.detach_model_runtime_for_reference_change(id))return EditorCommandResult::failed("detach");
        const auto r=write_asset_reference(scene,id,slot,value);if(!r.success)return EditorCommandResult::failed(r.error);
        const auto next=scene.queue_model_reference_runtime(id);if(generation)*generation=next;
        return next?EditorCommandResult::ok():EditorCommandResult::failed("queue");
    }
    EditorCommandResult write_mesh_reference(const GameObjectId& id,const AssetReferenceSlot& slot,const AssetReferenceValue& value) override {
        const auto r=write_asset_reference(scene,id,slot,value);
        return r.success&&scene.resolve_mesh_reference_binding(id,slot.slot_index,scene.mesh_reference_request_generation(id)+1)?
            EditorCommandResult::ok():EditorCommandResult::failed("mesh binding");
    }
    EditorCommandResult write_material_reference(const GameObjectId& id,const AssetReferenceSlot& slot,const AssetReferenceValue& value) override {
        const auto r=write_asset_reference(scene,id,slot,value);
        return r.success&&(slot.component_type==ComponentType::Model?scene.resolve_model_material_bindings(id):scene.resolve_material_reference_binding(id,slot.slot_index))?EditorCommandResult::ok():EditorCommandResult::failed("material binding");
    }
};
struct Fixture {
    Target target;EditorCommandStack stack;EditorEditSession edit;
    EditorCommandContext context{"resource-project","resource-scene",1,&target};
    std::filesystem::path root;GameObjectId id,parent;
    explicit Fixture(bool model_registry=false) {
        root=std::filesystem::temp_directory_path()/"sentwin_resource_drawers"/std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        std::filesystem::create_directories(root/"assets");
        const auto project=sentwin::core::ProjectContext::legacy_development(root,"Resource fixture",context.project_id);
        target.scene.set_project_context(project);
        if(model_registry) {
            // Controlled registry fixture: no Assimp import or artifact decode is claimed here.
            sentwin::assets::RuntimeAssetRegistrySnapshot snapshot;snapshot.project_uuid=context.project_id;
            sentwin::assets::AssetRegistryEntry entry;entry.handle.uuid="model:fixture";entry.type=sentwin::assets::AssetType::Model;entry.relative_path="models/fixture.model";
            check(snapshot.artifacts.register_asset(entry)==sentwin::assets::AssetRegistrationResult::Added,"Artifact registry fixture");
            sentwin::assets::PersistentArtifactEntry dependency;dependency.uuid=entry.handle.uuid;dependency.type=entry.type;dependency.relative_path=entry.relative_path;
            dependency.source_uuid="source-fixture";dependency.source_path="models/fixture.fbx";snapshot.dependencies.upsert(dependency);
            check(target.scene.asset_manager().install_runtime_registry_snapshot(project,std::move(snapshot)),"install controlled registries");
            std::filesystem::create_directories(project.assets_root/"models");
            sentwin::assets::ModelSourceMeta meta;meta.source_uuid=dependency.source_uuid;meta.source_path=dependency.source_path;
            meta.source_hash="fixture";meta.settings_hash="fixture";meta.model_artifact_uuid=dependency.uuid;
            check(sentwin::assets::save_model_source_meta(meta,sentwin::assets::model_meta_path(project.assets_root/dependency.source_path)),"fixture Model Meta");
        } else target.scene.initialize_asset_manager();
        parent=target.scene.create_game_object("Parent").id();id=target.scene.create_game_object("Equipment").id();
        auto* object=target.scene.game_object(id);object->add_component<TransformComponent>()->local_position()={1,2,3};
        object->add_component<ModelComponent>();object->add_component<MeshRendererComponent>();object->set_active(false);
        check(target.scene.set_game_object_parent(id,parent),"fixture parent");
        target.selection.select(id);target.revision_enabled=true;target.revision.initialize_clean();stack.set_scope(context.command_scope());
    }
    InspectorResourceTarget identity(InspectorResourceKind kind)const{return {context.command_scope(),id,kind};}
    EditorCommandResult bind(InspectorResourceKind kind,const std::string& uuid,bool editable=true) {
        return InspectorResourceController::bind(target.scene,stack,edit,context,identity(kind),uuid,editable).command;
    }
    void unchanged_object() {
        const auto* o=target.scene.game_object(id);check(o&&o->id()==id&&o->name()=="Equipment"&&o->parent_id()==parent&&!o->active()&&
            o->component<TransformComponent>()->local_position()==glm::vec3(1,2,3),"resource change preserves GameObject identity/hierarchy/Transform/Active");
    }
};
void binding_tests() {
    Fixture f;const auto model=f.identity(InspectorResourceKind::Model),mesh=f.identity(InspectorResourceKind::Mesh),material=f.identity(InspectorResourceKind::Material);
    check(InspectorResourceController::read_model(f.target.scene,model,model.scope)->state==ModelComponentDisplay::State::Unassigned,"Unassigned not Loading");
    check(f.bind(model.kind,"model:a").success&&f.stack.undo_count()==1,"Model command one history");
    f.unchanged_object();const auto a=f.target.scene.model_runtime_generation(f.id);
    check(InspectorResourceController::read_model(f.target.scene,model,model.scope)->state==ModelComponentDisplay::State::Missing,"Missing UUID retained");
    check(f.bind(model.kind,"model:b").success&&f.target.scene.model_runtime_generation(f.id)>a,"rapid Model replacement advances Generation");
    Scene::PendingModelInstance old;old.game_object_id=f.id;old.model_ref={"model:a"};old.runtime_generation=a;
    f.target.scene.mark_model_missing(old);
    check(f.target.scene.game_object(f.id)->component<ModelComponent>()->model_ref().uuid=="model:b"&&
        std::none_of(f.target.scene.missing_model_instances().begin(),f.target.scene.missing_model_instances().end(),[](const auto& p){return p.model_ref.uuid=="model:a";}),"old completion rejected");
    const auto b=f.target.scene.model_runtime_generation(f.id);
    check(f.stack.undo(f.context).success&&f.target.scene.model_runtime_generation(f.id)>b,"Undo issues a fresh Model request");
    check(f.stack.redo(f.context).success&&f.target.scene.game_object(f.id)->component<ModelComponent>()->model_ref().uuid=="model:b","Model Redo");
    check(f.bind(model.kind,{}).success&&f.target.scene.game_object(f.id)->component<ModelComponent>()->runtime_instance()==nullptr,"clear Model");
    const auto count=f.stack.undo_count();check(f.bind(model.kind,{}).success&&f.stack.undo_count()==count,"no change no history");
    check(!f.bind(model.kind,"model:c",false).success&&f.stack.undo_count()==count,"read-only source intent cannot edit owner");
    auto stale=model;++stale.scope.scene_generation;
    check(!InspectorResourceController::bind(f.target.scene,f.stack,f.edit,f.context,stale,"model:c",true).command.success,"stale Scene Scope");
    stale=model;stale.scope.project_uuid="other";
    check(!InspectorResourceController::bind(f.target.scene,f.stack,f.edit,f.context,stale,"model:c",true).command.success,"stale Project Scope");
    check(f.bind(mesh.kind,"mesh:primitive:cube").success,"existing MeshRef command");
    const auto generation=f.target.scene.mesh_reference_request_generation(f.id);
    check(f.bind(mesh.kind,"mesh:missing").success,"Missing Mesh safe state");
    const auto missing=InspectorResourceController::read_mesh(f.target.scene,mesh,mesh.scope);
    check(missing&&missing->missing_mesh&&!f.target.scene.resolve_mesh_reference_binding(f.id,0,generation),"old Mesh generation rejected");
    check(f.stack.undo(f.context).success&&f.target.scene.game_object(f.id)->component<MeshRendererComponent>()->mesh().asset,"Mesh Undo restores runtime");
    check(f.bind(material.kind,"missing:material-fixture").success,"Missing Material reference");
    auto display=InspectorResourceController::read_mesh(f.target.scene,material,material.scope);
    check(display&&display->missing_material&&display->default_material,"Material fallback remains read-only");
    check(!InspectorResourceController::apply_material_values(f.target.scene,material,material.scope,"missing:material-fixture",Material{},true).success,"no edits to fallback");
    check(f.bind(material.kind,{}).success,"clear Material uses original command");f.unchanged_object();
    auto asset=f.target.scene.asset_manager().create_material_asset("Fixture");
    check(f.bind(material.kind,asset->handle.uuid).success,"Material replacement");
    Material values;values.roughness=.2f;
    const auto original=asset->material.roughness;
    check(!InspectorResourceController::apply_material_values(f.target.scene,material,material.scope,asset->handle.uuid,values,true).success&&asset->material.roughness==original,"component Inspector must not bypass asset edit/save authority");
    check(!InspectorResourceController::apply_material_values(f.target.scene,material,material.scope,"stale",values,true).success,"stale inline identity rejected");
    f.target.scene.game_object(f.id)->remove_component(ComponentType::Model);
    check(!f.bind(model.kind,"model:c").success&&!InspectorResourceController::read_model(f.target.scene,model,model.scope),"component loss");
    check(f.target.scene.remove_game_object_for_command(f.id)&&!f.bind(material.kind,{}).success,"deleted object rejection");
}
void picker_and_drop_tests() {
    Fixture f;auto& assets=f.target.scene.asset_manager();
    MaterialAsset material;material.handle.uuid="fixture-material";material.name="Fixture";
    const auto path=f.root/"assets"/L"中文 material.mat";std::string error;
    check(MaterialAssetSerializer::save(material,path,&error)&&assets.apply_project_asset_created_or_modified(path,&error),"register independent Material file");
    const auto t=f.identity(InspectorResourceKind::Material);
    const auto items=InspectorResourceController::picker_items(f.target.scene,t.kind);
    check(items.size()==1&&items[0].id==material.handle.uuid,"Picker UUID snapshot");
    check(InspectorResourceController::choose(f.target.scene,f.stack,f.edit,f.context,t,material.handle.uuid,true).command.success,"Picker choice uses current Registry");
    const auto moved=f.root/"assets"/L"moved 中文.mat";std::filesystem::rename(path,moved);
    check(assets.apply_project_asset_moved(path,moved,&error),"fixture incremental move");
    check(InspectorResourceController::read_mesh(f.target.scene,t,t.scope)->material_uuid==material.handle.uuid,"move keeps UUID");
    check(f.bind(t.kind,{}).success,"clear before moved picker choice");
    check(InspectorResourceController::choose(f.target.scene,f.stack,f.edit,f.context,t,material.handle.uuid,true).command.success,"old Picker identity resolves new path");
    const std::string payload_path=sentwin::core::path_to_utf8(moved);std::vector<char> bytes(payload_path.begin(),payload_path.end());bytes.push_back(0);
    check(f.bind(t.kind,{}).success&&InspectorResourceController::drop(f.target.scene,f.stack,f.edit,f.context,t,bytes,{},true).command.success,"Project Material drop replaces reference");
    bytes.pop_back();check(!InspectorResourceController::drop(f.target.scene,f.stack,f.edit,f.context,t,bytes,{},true).command.success,"nonterminated payload rejected");
    const auto count=f.stack.undo_count();check(assets.apply_project_asset_deleted(moved),"fixture missing resource");
    check(!InspectorResourceController::choose(f.target.scene,f.stack,f.edit,f.context,t,material.handle.uuid,true).command.success&&f.stack.undo_count()==count,"stale picker choice no history");
    auto model=f.identity(InspectorResourceKind::Model);auto drag=make_model_asset_drag(f.context.project_id,5,"model:fixture");check(drag.has_value(),"drag fixture");
    drag->scene_generation=f.context.scene_generation;bytes.resize(sizeof(*drag));std::memcpy(bytes.data(),&*drag,sizeof(*drag));
    check(!InspectorResourceController::drop(f.target.scene,f.stack,f.edit,f.context,model,bytes,6,true).command.success,"stale project drag rejected");
    check(!InspectorResourceController::drop(f.target.scene,f.stack,f.edit,f.context,model,bytes,{},true).command.success,"project closing rejects drag");
    ++drag->scene_generation;std::memcpy(bytes.data(),&*drag,sizeof(*drag));
    check(!InspectorResourceController::drop(f.target.scene,f.stack,f.edit,f.context,model,bytes,5,true).command.success,"stale Scene drag rejected");
}
void model_slot_binding_tests() {
    Fixture f;auto& scene=f.target.scene;auto& assets=scene.asset_manager();
    auto model=std::make_shared<sentwin::assets::ModelAsset>();model->handle.uuid="model:slots";
    model->name="Slots";model->root_node=0;
    model->bounds=Aabb(glm::vec3(-1),glm::vec3(1));
    sentwin::assets::ModelNode node;node.name="Root";node.source_node_path="/root/stable-node";node.mesh_refs={{"mesh:slots"}};
    node.local_bounds=model->bounds;
    model->nodes={node};model->mesh_refs=node.mesh_refs;
    auto source=std::make_shared<sentwin::assets::MaterialAsset>();source->handle.uuid="imported:original";source->name="Source";
    model->material_refs={source->handle};
    auto geometry=std::make_shared<sentwin::assets::MeshRenderMetadata>();geometry->handle=node.mesh_refs[0];
    sentwin::assets::SubMesh a;a.first_index=0;a.index_count=3;a.material_ref=source->handle;
    auto b=a;b.first_index=3;geometry->submeshes={a,b};
    ModelInstanceCreateInfo info;info.model=model;info.game_object_id=f.id;info.materials={source};info.source_materials.emplace(source->handle.uuid,*source);
    info.meshes.emplace(geometry->handle.uuid,ModelInstanceMeshBinding{geometry->handle,geometry,"stable-content"});
    std::string error;auto* instance=scene.create_model_instance(info,&error);check(instance!=nullptr,error.c_str());
    const auto slot=instance->material_slots().at(0).id,other=instance->material_slots().at(1).id;
    auto target=f.identity(InspectorResourceKind::ModelMaterial);target.stable_slot_id=slot;
    ::MaterialAsset authored;authored.handle.uuid="material:authored-red";authored.name="Red";authored.material.base_color={1,0,0};
    const auto path=f.root/"assets"/"shared.mat";
    check(MaterialAssetSerializer::save(authored,path,&error)&&assets.apply_project_asset_created_or_modified(path,&error),"authored Model binding fixture");
    check(InspectorResourceController::choose(scene,f.stack,f.edit,f.context,target,authored.handle.uuid,true).command.success,"Model slot picker bind");
    check(f.stack.undo_count()==1&&instance->material(0,"mesh:slots",0,source->handle).base_color==glm::vec4(1,0,0,1)&&
        instance->material(0,"mesh:slots",1,source->handle).base_color==source->base_color,"Only requested Model slot must change");
    auto* component=scene.game_object(f.id)->component<ModelComponent>();
    check(component->material_overrides().size()==1&&component->material_overrides().at(slot)==authored.handle.uuid&&!component->material_overrides().contains(other),"persistent stable slot identity");
    check(f.stack.undo(f.context).success&&component->material_overrides().empty()&&f.stack.redo(f.context).success,"Model binding Undo/Redo");
    auto duplicate=scene.duplicate_model_instance(instance);const auto* duplicate_owner=scene.game_object_for_model(duplicate);
    check(duplicate_owner&&duplicate_owner->component<ModelComponent>()->material_overrides()==component->material_overrides(),"Duplicate preserves object bindings");
    auto green=authored;green.material.base_color={0,1,0};
    sentwin::assets::MaterialTextureBinding missing_texture;missing_texture.texture_ref={"texture:missing-override"};green.textures={missing_texture};
    assets.register_material_asset(green);scene.publish_material_updates();
    check(instance->material(0,"mesh:slots",0,source->handle).base_color==glm::vec4(0,1,0,1)&&
        duplicate->material(0,"mesh:slots",0,source->handle).base_color==glm::vec4(0,1,0,1),"Shared UUID content reaches both Model objects");
    const auto peer_id=scene.create_game_object("Shared Mesh").id();scene.game_object(peer_id)->add_component<MeshRendererComponent>();
    const InspectorResourceTarget mesh_a{f.context.command_scope(),f.id,InspectorResourceKind::Material},
        mesh_b{f.context.command_scope(),peer_id,InspectorResourceKind::Material};
    const auto preview_generation=assets.material_content_generation(authored.handle.uuid);
    check(InspectorResourceController::choose(scene,f.stack,f.edit,f.context,mesh_a,authored.handle.uuid,true).command.success&&
        InspectorResourceController::choose(scene,f.stack,f.edit,f.context,mesh_b,authored.handle.uuid,true).command.success,"Two ordinary Mesh references to same UUID");
    auto* renderer_a=scene.game_object(f.id)->component<MeshRendererComponent>();auto* renderer_b=scene.game_object(peer_id)->component<MeshRendererComponent>();
    check(renderer_a->material_ref().asset==renderer_b->material_ref().asset&&renderer_a->material_ref().asset->material.base_color==glm::vec3(0,1,0)&&
        assets.material_content_generation(authored.handle.uuid)==preview_generation,"Binding must not clone shared asset or overwrite unsaved preview from disk");
    check(InspectorResourceController::bind(scene,f.stack,f.edit,f.context,mesh_a,{},true).command.success&&
        renderer_b->material_ref().handle==authored.handle&&f.stack.undo(f.context).success,"Clearing one Mesh must not change other shared references");
    const auto model_target = f.identity(InspectorResourceKind::Model);
    ModelInspectorMaterials inspector_materials;
    inspector_materials.refresh(scene, model_target, *component);
    const auto rows = inspector_materials.slots(scene, *component);
    check(rows.size()==2&&rows[0].node_path==node.source_node_path&&rows[0].bindable,"Inspector reports real multi-slot context");
    const auto missing = inspector_materials.missing_textures();
    check(std::any_of(missing.begin(),missing.end(),[](const auto& warning){return warning.uuid=="texture:missing-override";})&&
        instance->material(0,"mesh:slots",0,source->handle).base_color_texture_ref==missing_texture.texture_ref,
        "Missing override texture must retain UUID and report fallback, not corrupt the slot binding");
    const auto refresh_rows = [&] {
        inspector_materials.refresh(scene, model_target, *component);
        return inspector_materials.slots(scene, *component);
    };
    check(refresh_rows().data() == rows.data(), "steady Inspector reuses the material rows");
    check(InspectorResourceController::bind(scene,f.stack,f.edit,f.context,target,{},true).command.success&&component->material_overrides().empty(),"Clear inherits source");
    check(refresh_rows()[0].effective_uuid == source->handle.uuid, "cache invalidates after clearing the override");
    check(f.stack.undo(f.context).success,"Clear Undo");
    check(refresh_rows()[0].uuid == authored.handle.uuid, "cache invalidates on Undo");
    check(InspectorResourceController::bind(scene,f.stack,f.edit,f.context,target,"missing:mat",true).command.success,"Missing Material UUID retained");
    check(refresh_rows()[0].missing && refresh_rows()[0].uuid == "missing:mat", "cached rows retain the Missing UUID");
    check(instance->material(0,"mesh:slots",0,source->handle).base_color==glm::vec4(1,0,1,1),"Missing binding must use recognizable magenta fallback");
    check(f.stack.undo(f.context).success,"Missing binding Undo");
    check(InspectorResourceController::bind(scene,f.stack,f.edit,f.context,mesh_a,{},true).command.success &&
        InspectorResourceController::bind(scene,f.stack,f.edit,f.context,mesh_b,{},true).command.success,
        "cold-reopen fixture leaves the saved material referenced only by Model slots");
    const auto saved_overrides=component->material_overrides();
    const auto scene_path=f.root/"slots.scene";check(scene.save_to_file(scene_path),"Scene save with slots");
    Scene reopened;reopened.set_project_context(assets.project_context());reopened.initialize_asset_manager();
    reopened.initialize_asset_registry();
    check(reopened.load_from_file(scene_path)&&reopened.game_object(f.id)->component<ModelComponent>()->material_overrides()==saved_overrides,"Scene slot save/reopen");
    check(reopened.asset_manager().asset_registry().find_by_uuid(authored.handle.uuid),
        "reopened Scene indexes the on-disk override");
    check(!reopened.asset_manager().loaded_material_asset(authored.handle.uuid),
        "Model-only override starts cold");
    const auto* reopened_model = reopened.create_model_instance(info, &error);
    check(reopened_model && reopened_model->material(0, "mesh:slots", 0, source->handle).base_color ==
        glm::vec4(1, 0, 0, 1),
        "reopened Model resolves the on-disk override instead of the missing material fallback");
    // Snapshot, clone and Prefab store no runtime addresses.
    const auto snapshot=capture_subtree(scene,f.id,&error);check(snapshot.has_value(),"capture Model bindings");
    const auto cloned=clone_subtree_snapshot(*snapshot,"Cloned",&error);check(cloned.has_value(),"clone Model bindings");
    bool found=false;for(const auto& c:cloned->snapshot.root.components)if(const auto* m=std::get_if<ModelSnapshot>(&c))found=m->material_overrides==saved_overrides;
    check(found,"Subtree clone lost Model bindings");
    PrefabData prefab;prefab.asset_uuid={"prefab:slots"};prefab.root_node_id={"root"};
    PrefabNodeData root;root.id=prefab.root_node_id;root.name="Root";root.components={TransformSnapshot{},ModelSnapshot{model->handle,kComponentSnapshotVersion,saved_overrides}};prefab.nodes={root};
    const auto prefab_path=f.root/"slots.prefab";PrefabData loaded;
    check(sentwin::assets::PrefabAssetSerializer::save(prefab,prefab_path,&error)&&sentwin::assets::PrefabAssetSerializer::load(prefab_path,loaded,&error)&&
        std::get<ModelSnapshot>(loaded.nodes[0].components[1]).material_overrides==saved_overrides,"Prefab roundtrip Model overrides");
    // An in-flight Model result must take CURRENT component values at attach.
    check(scene.detach_model_runtime_for_reference_change(f.id),"detach for async fixture");
    component->set_material_override(slot,"missing:newer");
    auto* replacement=scene.create_model_instance(info,&error);
    check(replacement&&replacement->material_source_uuid(0,"mesh:slots",0,source->handle)=="missing:newer","late model result overwrote newer binding");
    // Changed source => old binding is an orphan and cannot be assigned anew.
    check(scene.detach_model_runtime_for_reference_change(f.id),"detach reimport fixture");
    info.meshes.at("mesh:slots").content_version="changed-content";
    replacement=scene.create_model_instance(info,&error);
    check(replacement&&!replacement->material_slot(slot)&&component->material_overrides().contains(slot),"unmatched reimport must retain orphan");
    const auto reimported_rows = refresh_rows();
    check(reimported_rows.size() == 3 && reimported_rows.back().orphan && reimported_rows.back().id == slot,
        "new runtime invalidates the old cached rows and preserves the orphan");
    check(!InspectorResourceController::choose(scene,f.stack,f.edit,f.context,target,authored.handle.uuid,true).command.success,"cannot bind a new resource to stale slot");
    check(InspectorResourceController::bind(scene,f.stack,f.edit,f.context,target,{},true).command.success&&f.stack.undo(f.context).success&&component->material_overrides().at(slot)=="missing:newer","orphan clear and Undo safely preserve unapplied identity");
    auto stale=target;stale.scope.project_uuid="other";const auto history=f.stack.undo_count();
    check(!InspectorResourceController::bind(scene,f.stack,f.edit,f.context,stale,{},true).command.success&&f.stack.undo_count()==history,"Project isolation for slot");
    auto context=f.context;++context.scene_generation;
    SetMaterialReferenceCommand old(f.context.project_id,f.context.scene_id,f.context.scene_generation,f.id,
        {ComponentType::Model,ComponentPropertyId::ModelMaterialReference,0,AssetReferenceType::Material,slot},{"old"},{"new"});
    check(!old.execute(context).success,"old Scene command rejected");
    const auto deleted=capture_subtree(scene,f.id,&error);
    const auto deleted_overrides=component->material_overrides();
    check(deleted.has_value()&&scene.remove_game_object(f.id),"delete Model target");
    check(!old.execute(f.context).success,"deleted Model command target rejected");
    check(restore_subtree(scene,*deleted,deleted->original_parent_id,deleted->original_sibling_index).success&&
        scene.game_object(f.id)->component<ModelComponent>()->material_overrides()==deleted_overrides,
        "Delete/Undo subtree restoration lost guarded Model material bindings");
}
void material_failure_safety_tests() {
    using S=sentwin::assets::MaterialResourceState;
    namespace fs=std::filesystem;
    Fixture f;auto& scene=f.target.scene;auto& assets=scene.asset_manager();std::string error;
    const auto target=f.identity(InspectorResourceKind::Material);
    ::MaterialAsset source;source.handle.uuid="material:safety";source.name="Safety";source.material.base_color={.2f,.3f,.4f};
    const auto path=f.root/"assets"/"Safety.mat";
    check(assets.material_status({}).state==S::Unbound,"unbound is distinct from missing");
    check(MaterialAssetSerializer::save(source,path,&error)&&assets.apply_project_asset_created_or_modified(path,&error),"real material file fixture");
    check(InspectorResourceController::choose(scene,f.stack,f.edit,f.context,target,source.handle.uuid,true).command.success,"bind safety fixture");
    auto* renderer=scene.game_object(f.id)->component<MeshRendererComponent>();
    f.target.revision.initialize_clean();
    check(assets.material_status(source.handle.uuid).state==S::Resolved,"valid source not Resolved");
    fs::remove(path);check(assets.apply_project_asset_deleted(path),"real removal event");scene.publish_material_updates();
    check(renderer->material_ref().handle==source.handle&&renderer->material_ref().asset==assets.missing_material_asset()&&
        renderer->material_ref().asset->material.base_color==glm::vec3(1,0,1)&&assets.material_status(source.handle.uuid).state==S::MaterialMissing,
        "file deletion must retain UUID and use visible safe fallback");
    check(MaterialAssetSerializer::save(source,path,&error)&&assets.apply_project_asset_created_or_modified(path,&error),"reappearance event");scene.publish_material_updates();
    check(renderer->material_ref().asset->handle==source.handle&&assets.material_status(source.handle.uuid).state==S::Resolved,"original UUID did not recover");
    const auto moved=f.root/"assets"/L"移动 Safety.mat";fs::rename(path,moved);
    check(assets.apply_project_asset_moved(path,moved,&error)&&renderer->material_ref().handle==source.handle,"move must preserve material identity");
    {std::ofstream corrupt(moved,std::ios::binary|std::ios::trunc);corrupt<<"{ broken material";}
    const auto generation=assets.material_content_generation(source.handle.uuid);
    const auto status_generation=assets.material_status_generation();
    Log::clear_editor_messages();
    for(int n=0;n<5;++n)check(!assets.apply_project_asset_created_or_modified(moved,&error),"corrupt material accepted");
    auto status=assets.material_status(source.handle.uuid);
    check(status.state==S::ParseFailed&&status.last_good_available&&renderer->material_ref().asset->material.base_color==source.material.base_color&&
        assets.material_content_generation(source.handle.uuid)==generation,"parse failure replaced last good data or advanced generation");
    check(assets.material_status_generation() > status_generation,
        "parse failure invalidates Inspector status even when last good material content is unchanged");
    assets.reload_material_assets();
    const auto messages=Log::consume_editor_messages(1024);
    check(std::count_if(messages.begin(),messages.end(),[](const auto& message){return message.text.starts_with("Material parse failed: uuid='material:safety'");})==1,
        "repeated corrupt-file events/Refresh must emit one useful Console summary, not per-frame warnings");
    check(assets.asset_registry().contains_uuid(source.handle.uuid)&&assets.material_status(source.handle.uuid).state==S::ParseFailed,
        "explicit Refresh must not reclassify known corrupt material as deleted identity");
    {std::ifstream raw(moved);std::string content{std::istreambuf_iterator<char>(raw),{}};check(content=="{ broken material","failed parse overwrote source file");}
    const auto failed_generation=assets.material_status_generation();
    check(MaterialAssetSerializer::save(source,moved,&error)&&assets.apply_project_asset_created_or_modified(moved,&error),"repair same identity");scene.publish_material_updates();
    check(assets.material_status(source.handle.uuid).state==S::Resolved && assets.material_status_generation()>failed_generation,
        "repair of identical content invalidates cached parse error");
    auto with_texture=source;sentwin::assets::MaterialTextureBinding binding;binding.semantic=sentwin::assets::MaterialTextureSemantic::Normal;binding.texture_ref.uuid="texture:safety-normal";with_texture.textures={binding};
    check(MaterialAssetSerializer::save(with_texture,moved,&error)&&assets.apply_project_asset_created_or_modified(moved,&error),"material with absent texture");scene.publish_material_updates();
    check(assets.material_status(source.handle.uuid).state==S::TextureMissing&&renderer->material_ref().asset->textures[0].texture_ref==binding.texture_ref,"texture Missing must retain semantic UUID");
    auto normal=sentwin::assets::create_default_texture_asset(sentwin::assets::DefaultTextureKind::Normal);
    check(normal->color_space==sentwin::assets::ColorSpace::Linear&&normal->data[0]==std::byte{128}&&normal->data[1]==std::byte{128}&&normal->data[2]==std::byte{255},"flat Normal fallback must not be white/sRGB");
    normal->handle=binding.texture_ref;
    const auto texture_path=assets.project_context().artifact_root()/"safety.texture";
    fs::create_directories(texture_path.parent_path());check(sentwin::assets::ModelArtifactWriter::write(*normal,texture_path,&error),"actual texture restore fixture");
    assets.reload_material_assets();scene.publish_material_updates();
    check(assets.material_status(source.handle.uuid).state==S::Resolved,"dependency reappearance through original registry invalidation did not resolve");
    check(!f.target.revision.is_modified(),"shared material/dependency content dirtied bound Scene");
    auto replacement=source;replacement.handle.uuid="material:safety-replacement";replacement.name="Replacement";
    const auto replacement_path=f.root/"assets"/"Replacement.mat";
    check(MaterialAssetSerializer::save(replacement,replacement_path,&error)&&assets.apply_project_asset_created_or_modified(replacement_path,&error),"replacement fixture");
    check(InspectorResourceController::choose(scene,f.stack,f.edit,f.context,target,replacement.handle.uuid,true).command.success,"rapid replacement");
    with_texture.material.base_color={1,0,0};assets.register_material_asset(with_texture);scene.publish_material_updates();
    check(renderer->material_ref().handle==replacement.handle&&renderer->material_ref().asset->handle==replacement.handle&&f.target.revision.is_modified(),"late old update overwrote new binding or binding failed to dirty Scene");
    assets.cleanup();check(assets.material_status(source.handle.uuid).state==S::MaterialMissing,"project close retained old parse/cache status");
    AssetManager cold;sentwin::assets::RuntimeAssetRegistrySnapshot registry;
    const auto project=sentwin::core::ProjectContext::legacy_development(f.root,"Cold fixture",f.context.project_id);registry.project_uuid=project.project_uuid;
    sentwin::assets::AssetRegistryEntry stale;stale.handle.uuid="cold-missing-material";stale.type=sentwin::assets::AssetType::Material;
    stale.relative_path=sentwin::core::path_from_utf8("缺失的长名称材质.mat");
    check(registry.assets.register_asset(stale)==sentwin::assets::AssetRegistrationResult::Added&&cold.install_runtime_registry_snapshot(project,std::move(registry),&error),"cold stale Registry fixture");
    check(cold.material_status(stale.handle.uuid).state==S::MaterialMissing&&!cold.material_asset(stale.handle.uuid),"missing file in a published index must not be labelled corrupt/ParseFailed");
    check(cold.material_status(stale.handle.uuid).diagnostic.find("缺失的长名称材质.mat")!=std::string::npos,
        "missing source diagnostic must retain the UTF-8 filename");
}
void drawer_tests() {
    ImGui::CreateContext();auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.DisplaySize={900,720};io.DeltaTime=1.f/60;
    io.BackendFlags|=ImGuiBackendFlags_RendererHasTextures;ImGui::GetPlatformIO().Renderer_TextureMaxWidth=4096;
    ImGui::GetPlatformIO().Renderer_TextureMaxHeight=4096;io.Fonts->AddFontDefault();EditorTheme::apply(1);i18n::set_locale(i18n::Locale::English);
    ModelComponentDisplay model;MeshRendererComponentDisplay mesh;
    std::vector<ModelMaterialSlotDisplay> model_slots;
    InspectorResourceAction action;std::string text;bool use_model=true, drag_material=false;
    bool use_slots=false, editable=true, capture_text=true;
    float width=140;
    std::optional<ModelMaterialAction> slot_action;
    constexpr ImTextureID material_thumbnail=111;
    constexpr ImTextureID material_detail=112;
    std::vector<std::pair<std::string,std::uint32_t>> requests;
    const InspectorMaterialPreview record_preview=[&](std::string_view uuid, std::uint32_t extent) {
        requests.emplace_back(uuid,extent);
        return extent==64 ? material_thumbnail : material_detail;
    };
    InspectorMaterialPreview preview;
    const char drag_path[]="E:/Assets/深蓝磨砂金属外壳.mat";
    const auto draw=[&] {
        requests.clear();
        ImGui::NewFrame();ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({width,650});ImGui::Begin("Resource fixture");
        if (capture_text) ImGui::LogToBuffer();
        if(drag_material && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceExtern|ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
            ImGui::SetDragDropPayload(project_drag_payload::material,drag_path,sizeof(drag_path));
            ImGui::EndDragDropSource();
        }
        if (use_slots) {
            slot_action.reset();
            if (model_material_slots_header(model_slots.size()))
                slot_action=draw_model_material_slots(model_slots,editable,preview);
        }
        else {
            action=use_model?draw_model_reference_fields(model):draw_mesh_renderer_reference_fields(mesh,editable,preview);
            if(use_model) draw_model_runtime_fields(model);
        }
        if (capture_text) { text=GImGui->LogBuffer.c_str(); ImGui::LogFinish(); }
        ImGui::End();ImGui::Render();
    };
    const auto rendered=[&](ImTextureID texture) {
        for (auto* list : ImGui::GetDrawData()->CmdLists)
            for (const auto& command : list->CmdBuffer)
                if (!command.TexRef._TexData && command.TexRef._TexID==texture && command.ElemCount)
                    return true;
        return false;
    };
    const auto click=[&](ImVec2 p) {io.AddMousePosEvent(p.x,p.y);io.AddMouseButtonEvent(0,false);draw();io.AddMouseButtonEvent(0,true);draw();
        const auto pressed=action;io.AddMouseButtonEvent(0,false);draw();return action.kind==InspectorResourceAction::Kind::None?pressed:action;};
    const auto locate=[&](const char* label, const char* slot=nullptr, bool popup=false) {
        draw();
        auto* window=ImGui::FindWindowByName("Resource fixture");
        if (popup) {
            check(!GImGui->OpenPopupStack.empty(), "material actions popup is open");
            window=GImGui->OpenPopupStack.back().Window;
            check(window!=nullptr, "material actions popup has a window");
        }
        const auto id=ImHashStr(label,0,slot ? ImHashStr(slot,0,window->ID) : window->ID);
        const auto min=window->Pos;
        const auto size=window->Size;
        for(float y=min.y+4;y<min.y+size.y-3;y+=4)
            for(float x=min.x+9;x<min.x+size.x-3;x+=8) {
                io.AddMousePosEvent(x,y);draw();
                if(GImGui->HoveredId==id) return ImVec2{x,y};
            }
        throw std::runtime_error(std::string("resource control missing or clipped: ")+label);
    };
    draw();draw();check(text.find("Unbound")!=std::string::npos,"Unassigned model uses the common unbound label");
    check(click(locate("Select Model...")).kind==InspectorResourceAction::Kind::Select,"narrow Model Select uses its original ID");
    check(click(locate("Clear Model")).kind==InspectorResourceAction::Kind::Clear,"narrow Model Clear uses its original ID");
    model.uuid="model:missing";model.state=ModelComponentDisplay::State::Missing;
    model.filename="用来验证窄面板长中文名称的测试模型.obj";
    model.path="E:/Assets/"+model.filename;
    draw();check(text.find("Model Missing · Reselect")!=std::string::npos &&
        text.find(model.uuid)==std::string::npos && text.find(model.path)==std::string::npos,
        "Missing model summarizes state without inline diagnostics");
    click(locate("###InspectorModelDetails"));draw();
    check(text.find(model.uuid)!=std::string::npos && text.find(model.path)!=std::string::npos &&
        text.find("GameObject placeholder")!=std::string::npos, "Model details retain identity, path and fallback");
    model.has_runtime=true;model.nodes=2;model.state=ModelComponentDisplay::State::Failed;draw();check(text.find("Failed")!=std::string::npos,"Failed UI");
    model.state=ModelComponentDisplay::State::Loading;draw();check(text.find("Loading")!=std::string::npos,"Loading UI");
    use_model=false;draw();draw();check(text.find("Unbound")!=std::string::npos,"empty resource slots are Unbound");
    mesh.mesh_uuid="mesh:fixture";mesh.mesh_name="Fixture Mesh";draw();
    check(text.find("Bound · Read Only")!=std::string::npos,"bound Mesh marks its existing read-only permission");
    mesh.material_uuid="material:long-binding-identity";
    mesh.material_name="深蓝磨砂金属外壳专用材质及表面涂层颜色测试样本";
    mesh.material_path="E:/Long project name/Assets/Materials/Shared Materials/深蓝磨砂金属外壳.mat";
    mesh.status={sentwin::assets::MaterialResourceState::MaterialMissing,"fixture source file disappeared",false};
    mesh.missing_material=true;
    mesh.material_fallback="material:missing (magenta)";
    preview=record_preview;
    EditorTheme::apply(1.5f);
    draw();
    check(text.find("Material Missing")!=std::string::npos &&
        text.find(mesh.material_uuid)==std::string::npos && text.find("fixture source file disappeared")==std::string::npos,
        "closed material details show one missing hint and hide technical diagnostics");
    const auto narrow_select=locate("Select Material...");
    const auto narrow_menu=locate("###MaterialSlotActions");
    const auto narrow_reference=locate("##MaterialReference");
    check(narrow_select.y==narrow_menu.y && narrow_menu.y==narrow_reference.y &&
        click(narrow_select).kind==InspectorResourceAction::Kind::Select,
        "140px column at 150% keeps the long Chinese reference, Select and menu in one row");
    click(narrow_menu);
    check(click(locate("Clear Material",nullptr,true)).kind==InspectorResourceAction::Kind::Clear,
        "Clear stays reachable from the narrow row menu");
    drag_material=true;
    io.AddMousePosEvent(narrow_reference.x,narrow_reference.y);io.AddMouseButtonEvent(0,true);draw();draw();
    check(action.kind==InspectorResourceAction::Kind::None,"material drop preview emits no write");
    io.AddMouseButtonEvent(0,false);draw();drag_material=false;
    check(action.kind==InspectorResourceAction::Kind::Drop && action.payload==std::vector<char>(std::begin(drag_path),std::end(drag_path)),
        "compact status row delivers the original Project drag payload");
    click(narrow_menu);click(locate("###InspectorMaterialDetails",nullptr,true));draw();
    check(text.find(mesh.material_uuid)!=std::string::npos && text.find(mesh.material_path)!=std::string::npos &&
        text.find(mesh.material_fallback)!=std::string::npos && text.find(mesh.status.diagnostic)!=std::string::npos,
        "details restore UUID, full path, failure and fallback");
    click({650,620});
    check(GImGui->OpenPopupStack.empty(), "clicking outside closes material details");
    mesh.missing_material=false;
    mesh.status={sentwin::assets::MaterialResourceState::Loading,{},false};draw();
    check(text.find("Loading")!=std::string::npos && text.find("Material Missing")==std::string::npos,"loading is distinct from missing");
    mesh.status={sentwin::assets::MaterialResourceState::ParseFailed,"fixture parse failure",false};draw();
    check(text.find("Parse Failed")!=std::string::npos && text.find("fixture parse failure")==std::string::npos,
        ("failed load shows its state and keeps the reason in details: "+text).c_str());
    editable=false;
    check(click(narrow_select).kind==InspectorResourceAction::Kind::None, "read-only material picker emits no action");
    check(click(narrow_reference).kind==InspectorResourceAction::Kind::None, "read-only material reference emits no action");

    mesh.status={sentwin::assets::MaterialResourceState::Resolved,{},true};
    draw();
    check(requests.empty(),"narrow layout prioritizes the material name and controls over thumbnails");
    width=440;
    draw();
    check(requests.size()==1 && requests.front()==std::pair{mesh.material_uuid, 64u} &&
        rendered(material_thumbnail), "read-only bound MeshRenderer draws its actual material thumbnail");
    mesh.status={sentwin::assets::MaterialResourceState::MaterialMissing,{},false};
    draw();
    check(requests.empty() && !rendered(material_thumbnail), "a missing binding never shows a previous sphere");

    ModelMaterialSlotDisplay left;left.id="model-slot-v1 left";left.node_path="/Left";left.source_name="Same Name";left.bindable=true;
    left.label="Source Material";left.effective_uuid="material:imported";
    left.status.state=sentwin::assets::MaterialResourceState::Resolved;
    auto right=left;right.id="model-slot-v1 right";right.node_path="/Right";
    right.uuid="material:override";right.effective_uuid=right.uuid;right.label="Replacement Material";
    left.duplicate_source_name=right.duplicate_source_name=true;
    model_slots={left,right};use_slots=true;editable=true;width=520;
    EditorTheme::apply(1);
    draw();draw();
    check(text.find("Left / Same Name")!=std::string::npos && text.find("Right / Same Name")!=std::string::npos,
        "same-name slots keep short node context");
    check(text.find("Source Material · Inherited")!=std::string::npos && text.find(right.label)!=std::string::npos,
        "resolved inheritance displays the real material name and an inheritance marker");
    check(requests.size()==2 && requests[0]==std::pair{left.effective_uuid,64u} &&
        requests[1]==std::pair{right.uuid,64u} && rendered(material_thumbnail),
        "visible inherited and overridden slots draw previews for their individual effective UUIDs");
    const auto source_reference=locate("##MaterialReference",left.id.c_str());
    io.AddMousePosEvent(source_reference.x+12,source_reference.y+12);
    for (int i=0;i<60;++i) draw();
    check(std::find(requests.begin(),requests.end(),std::pair{left.effective_uuid,256u})!=requests.end() &&
        rendered(material_detail) && !slot_action, "hovering the sphere previews the material without editing the slot");
    const auto right_menu=locate("###MaterialSlotActions",right.id.c_str());
    click(right_menu);
    click(locate("Create editable material copy",nullptr,true));
    check(slot_action&&slot_action->copy_source&&slot_action->slot_id==right.id,"source copy control must emit stable slot, not label/index");
    click(right_menu);
    click(locate("Restore Source Material",nullptr,true));
    check(slot_action && slot_action->slot_id==right.id && slot_action->action.kind==InspectorResourceAction::Kind::Clear,
        "restoring the source material emits Clear for the exact overridden slot");
    click(locate("###ModelMaterialSlots"));
    check(text.find("Source Material · Inherited")==std::string::npos && requests.empty(),
        "collapsed material section submits no preview work");
    click(locate("###ModelMaterialSlots"));
    model_slots[1].orphan=true;model_slots[1].bindable=false;model_slots[1].uuid="missing:retained";
    draw();
    check(text.find("Unmatched Slot")!=std::string::npos && text.find("Not Applied")!=std::string::npos,
        "an orphaned override remains visible with an explicit state");
    capture_text=false;
    io.AddMousePosEvent(-FLT_MAX,-FLT_MAX);
    model_slots.clear();
    for (int index = 0; index < 300; ++index) {
        auto row = left;
        row.id = "slot:" + std::to_string(index);
        row.effective_uuid = "material:" + std::to_string(index);
        model_slots.push_back(std::move(row));
    }
    draw(); draw();
    check(!requests.empty() && requests.size() < 25 && requests.front().first == "material:0",
        "the long material list requests previews for its visible top rows");
    auto* window = ImGui::FindWindowByName("Resource fixture");
    check(window && window->ScrollMax.y > 0, "the clipped rows preserve a scrollbar for the whole list");
    ImGui::SetScrollY(window, window->ScrollMax.y);
    draw(); draw();
    check(!requests.empty() && requests.size() < 25 && requests.back().first == "material:299",
        "scrolling the clipped list reaches the last material");
    click(locate("###MaterialSlotActions", model_slots.back().id.c_str()));
    click(locate("Create editable material copy",nullptr,true));
    check(slot_action && slot_action->copy_source && slot_action->slot_id == model_slots.back().id,
        "the clipped list preserves stable slot actions after scrolling");
    ImGui::DestroyContext();
}
void model_drop_and_runtime_tests() {
    Fixture f(true);const auto t=f.identity(InspectorResourceKind::Model);auto& scene=f.target.scene;
    check(!scene.asset_manager().asset_registry().contains_uuid("model:fixture"),"FBX is not required in ordinary AssetRegistry");
    const auto items=InspectorResourceController::picker_items(scene,t.kind);
    check(items.size()==1&&items[0].id=="model:fixture","Model picker uses Artifact identity");
    auto drag=make_model_asset_drag(f.context.project_id,5,"model:fixture");check(drag.has_value(),"Model drag fixture");
    drag->scene_generation=f.context.scene_generation;std::vector<char> bytes(sizeof(*drag));std::memcpy(bytes.data(),&*drag,sizeof(*drag));
    check(InspectorResourceController::drop(scene,f.stack,f.edit,f.context,t,bytes,5,true).command.success&&f.stack.undo_count()==1,"Project Model drop replaces via command");
    f.unchanged_object();
    check(InspectorResourceController::read_model(scene,t,t.scope)->state==ModelComponentDisplay::State::Loading,"registered pending Model is Loading");
    auto pending=scene.take_pending_model_instances();check(pending.size()==1,"one pending load, not another instance");
    check(f.stack.undo(f.context).success,"Undo during loading");scene.mark_model_missing(pending[0]);
    check(scene.game_object(f.id)->component<ModelComponent>()->model_ref().uuid.empty()&&scene.missing_model_instances().empty(),"old pending result after Undo rejected");
    check(f.stack.redo(f.context).success&&scene.model_runtime_generation(f.id)>pending[0].runtime_generation,"Redo fresh Generation");
    // Install a Scene-owned CPU runtime only to verify synchronous detach lifetime and safe display refresh.
    auto asset=std::make_shared<sentwin::assets::ModelAsset>();asset->handle.uuid="model:fixture";asset->name="Equipment";asset->root_node=0;
    asset->bounds=Aabb(glm::vec3(-1),glm::vec3(1));
    sentwin::assets::ModelNode node;node.name="Root";node.source_node_path="Root";node.local_bounds=asset->bounds;node.hierarchy_bounds=asset->bounds;asset->nodes.push_back(node);
    ModelInstanceCreateInfo info;info.model=asset;info.game_object_id=f.id;info.parent_id=f.parent;info.transform_is_local=true;info.active=false;
    info.transform.position={1,2,3};std::string error;auto* runtime=scene.create_model_instance(std::move(info),&error);
    if(!runtime)throw std::runtime_error("Scene-owned runtime fixture: "+error);
    check(InspectorResourceController::read_model(scene,t,t.scope)->state==ModelComponentDisplay::State::Ready,"empty-geometry CPU fixture has complete coverage");
    const auto snapshot=InspectorResourceController::read_model(scene,t,t.scope);
    check(f.bind(t.kind,{}).success&&scene.model_instances().empty(),"clear destroys old runtime through existing lifecycle");
    check(snapshot&&snapshot->nodes==1&&!InspectorResourceController::read_model(scene,t,t.scope)->has_runtime,"value snapshot survives detach; refreshed state does not reuse pointer");
    f.unchanged_object();
    check(InspectorResourceController::choose(scene,f.stack,f.edit,f.context,t,"model:fixture",true).command.success,"Model picker registry revalidation");
}
void panel_tests() {
    Fixture f(true);HierarchyController names;InspectorPanel panel;InspectorPanelResult result;
    ImGui::CreateContext();auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.DisplaySize={1000,800};io.DeltaTime=1.f/60;
    io.BackendFlags|=ImGuiBackendFlags_RendererHasTextures;ImGui::GetPlatformIO().Renderer_TextureMaxWidth=4096;
    ImGui::GetPlatformIO().Renderer_TextureMaxHeight=4096;io.Fonts->AddFontDefault();EditorTheme::apply(1);i18n::set_locale(i18n::Locale::English);
    bool collapsed=false;
    const auto draw=[&] {
        ImGui::NewFrame();ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({800,760});ImGui::SetNextWindowCollapsed(collapsed,ImGuiCond_Always);
        InspectorPanelFrame frame{&f.target.scene,f.target.selection,names,f.stack,f.edit,f.context,true,false,{},5};
        panel.draw(frame,result);ImGui::Render();
    };
    const auto mouse=[&](ImVec2 p,bool down){io.AddMousePosEvent(p.x,p.y);io.AddMouseButtonEvent(0,down);draw();};
    const auto locate=[&](const char* label) {
        const auto* window=ImGui::FindWindowByName(i18n::window("Inspector"));const auto id=ImHashStr(i18n::text(label),0,window->ID);
        for(float y=40;y<700;y+=4)for(float x=25;x<790;x+=30) {
            mouse({x,y},false);if(GImGui->HoveredId==id)return ImVec2{x,y};
        }throw std::runtime_error(std::string("native resource control not found: ")+label);
    };
    const auto click=[&](ImVec2 p){mouse(p,false);mouse(p,true);mouse(p,false);};
    draw();draw();check(f.stack.undo_count()==0&&!f.target.revision.is_modified(),"passive Panel no mutation");
    click(locate("Select Model..."));check(!GImGui->OpenPopupStack.empty(),"Panel opens Model picker");
    io.AddKeyEvent(ImGuiKey_Enter,true);draw();io.AddKeyEvent(ImGuiKey_Enter,false);draw();
    check(f.stack.undo_count()==1&&f.target.scene.game_object(f.id)->component<ModelComponent>()->model_ref().uuid=="model:fixture","real Panel picker binds through command");
    f.unchanged_object();click(locate("Clear Model"));
    check(f.stack.undo_count()==2&&f.target.scene.game_object(f.id)->component<ModelComponent>()->model_ref().uuid.empty(),"real Panel clear during load");
    check(f.stack.undo(f.context).success,"Panel clear Undo");
    click(locate("Select Model..."));check(!GImGui->OpenPopupStack.empty(),"reopen scoped picker");
    collapsed=true;++f.context.scene_generation;f.stack.set_scope(f.context.command_scope());draw();
    check(GImGui->OpenPopupStack.empty(),"hidden Scope change closes picker without submitting stale choice");
    collapsed=false;draw();click(locate("Select Model..."));f.target.selection.select(f.parent);draw();
    check(GImGui->OpenPopupStack.empty(),"selection switch cancels resource picker");
    ImGui::DestroyContext();
}
}
int run_inspector_resource_tests() {
    try {
        Log::init(std::filesystem::temp_directory_path()/"sentwin_resource_drawer_logs","SenTwinInspectorResourceTests");
        binding_tests();picker_and_drop_tests();model_slot_binding_tests();material_failure_safety_tests();model_drop_and_runtime_tests();drawer_tests();panel_tests();
        std::cout<<"Inspector Model/Mesh resource tests passed\n";return 0;
    }catch(const std::exception& e){if(ImGui::GetCurrentContext())ImGui::DestroyContext();std::cerr<<e.what()<<'\n';return 1;}
}
