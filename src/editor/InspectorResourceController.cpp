#include "InspectorResourceController.h"
#include "SetModelReferenceCommand.h"
#include "SetMeshReferenceCommand.h"
#include "SetMaterialReferenceCommand.h"
#include "ComponentPropertyCommand.h"
#include "../scene/ComponentPropertyRegistry.h"
#include "ModelAssetDrop.h"
#include "ModelAssetDropRegistry.h"
#include "EditorI18n.h"
#include "../scene/Scene.h"
#include "../scene/ModelComponent.h"
#include "../scene/MeshRendererComponent.h"
#include "../assets/MaterialAssetSerializer.h"
#include "../assets/import/ModelSourceMeta.h"
#include "../assets/texture/DefaultTextureAssets.h"
#include "../core/Utf8Path.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace sentwin::editor {
namespace {
using namespace sentwin::scene;
bool scoped(const InspectorResourceTarget& t,const EditorCommandScope& scope) {return scope.valid()&&t.scope==scope;}
EditorCommandResult unavailable() {return EditorCommandResult::failed("Resource target, identity or Scope is unavailable",EditorCommandError::TargetMissing);}
bool ui_resource(InspectorResourceKind kind){return kind==InspectorResourceKind::UITexture||kind==InspectorResourceKind::UIFont;}
ComponentType ui_component(InspectorResourceKind kind){return kind==InspectorResourceKind::UITexture?ComponentType::UIImage:ComponentType::UIText;}
ComponentPropertyId ui_property(InspectorResourceKind kind){return kind==InspectorResourceKind::UITexture?ComponentPropertyId::UIImageTextureReference:ComponentPropertyId::UITextFontUuid;}
sentwin::assets::AssetType resource_type(InspectorResourceKind kind){
    using sentwin::assets::AssetType;
    switch(kind){case InspectorResourceKind::Model:return AssetType::Model;case InspectorResourceKind::Mesh:return AssetType::Mesh;
    case InspectorResourceKind::Material:case InspectorResourceKind::ModelMaterial:return AssetType::Material;case InspectorResourceKind::UITexture:return AssetType::Texture;case InspectorResourceKind::UIFont:return AssetType::Font;}
    return AssetType::Unknown;
}
const AssetReferenceSlot* slot_for(InspectorResourceKind kind) {
    switch(kind) {
    case InspectorResourceKind::Model:return find_asset_reference_slot(ComponentType::Model,ComponentPropertyId::ModelReference,0);
    case InspectorResourceKind::Mesh:return find_asset_reference_slot(ComponentType::MeshRenderer,ComponentPropertyId::MeshRendererMeshReference,0);
    case InspectorResourceKind::Material:return find_asset_reference_slot(ComponentType::MeshRenderer,ComponentPropertyId::MeshRendererMaterialReference,0);
    case InspectorResourceKind::ModelMaterial:return find_asset_reference_slot(ComponentType::Model,ComponentPropertyId::ModelMaterialReference,0);
    case InspectorResourceKind::UITexture:case InspectorResourceKind::UIFont:return nullptr;
    }return nullptr;
}
std::optional<AssetReferenceSlot> slot_for(const InspectorResourceTarget& t) {
    const auto* base=slot_for(t.kind);if(!base)return {};
    auto slot=*base;slot.stable_slot_id=t.stable_slot_id;return slot;
}
bool allowed(const Scene& scene,const InspectorResourceTarget& t,const EditorCommandContext& c,const EditorCommandStack& stack,bool editable) {
    const auto slot=slot_for(t);
    return editable&&scoped(t,c.command_scope())&&stack.current_command_scope()==c.command_scope()&&stack.accepting_commands()&&
        (ui_resource(t.kind)?read_property(scene,t.object,ui_component(t.kind),ui_property(t.kind)).success:
        slot&&read_asset_reference(scene,t.object,*slot).success);
}
}
std::optional<ModelComponentDisplay> InspectorResourceController::read_model(const Scene& scene,const InspectorResourceTarget& t,const EditorCommandScope& scope) {
    if(!scoped(t,scope)||t.kind!=InspectorResourceKind::Model)return {};
    const auto* object=scene.game_object(t.object);const auto* component=object?object->component<ModelComponent>():nullptr;
    if(!component)return {};
    ModelComponentDisplay d;d.uuid=component->model_ref().uuid;
    const auto& assets=scene.asset_manager();
    if(const auto path=assets.reference_source_path(d.uuid)) {d.filename=path->filename().string();d.path=path->string();}
    const auto* model=component->runtime_instance();
    const auto add_slot=[&](const ModelMaterialSlot* slot,const std::string& id,const std::string& uuid) {
        ModelMaterialSlotDisplay display;display.id=id;display.uuid=uuid;
        display.status=assets.material_status(uuid);
        display.effective_uuid=uuid;
        if(uuid.empty()&&slot&&model) {
            display.effective_uuid=model->material_source_uuid(slot->source_material);
            if(display.effective_uuid!=slot->source_material.uuid) {
                display.status=assets.material_status(display.effective_uuid);
                if(const auto* artifact=assets.artifact_registry().find_by_uuid(display.effective_uuid);
                    artifact&&!artifact->missing&&artifact->type==sentwin::assets::AssetType::Material)
                    display.status={sentwin::assets::MaterialResourceState::Resolved,{},true};
                if(!display.status.diagnostic.empty())display.status.diagnostic+=" UUID: "+display.effective_uuid;
            } else if(model->source_material(slot->id))display.status={sentwin::assets::MaterialResourceState::Resolved,{},true};
        }
        display.missing=display.status.state==sentwin::assets::MaterialResourceState::MaterialMissing;
        display.orphan=slot==nullptr;display.bindable=slot&&slot->bindable;
        if(slot){display.node_path=slot->node_path;display.mesh_uuid=slot->mesh_uuid;
            display.submesh_index=slot->submesh_index;display.source_name=slot->source_name;}
        display.label=uuid.empty()?i18n::text("Inherit source material"):uuid;
        if(!uuid.empty()) {
            const auto* entry=assets.asset_registry().find_by_uuid(uuid);
            if(entry&&!display.missing) {display.label=sentwin::core::path_to_utf8(entry->relative_path.filename());
                display.path=sentwin::core::path_to_utf8(entry->relative_path);}
        }
        d.material_slots.push_back(std::move(display));
    };
    if(model)for(const auto& slot:model->material_slots()) {
        const auto found=component->material_overrides().find(slot.id);
        add_slot(&slot,slot.id,!slot.bindable||found==component->material_overrides().end()?std::string{}:found->second);
    }
    for(const auto& [id,uuid]:component->material_overrides())
        if(!model||!model->material_slot(id))add_slot(nullptr,id,uuid);
    if(!model) {
        if(!d.uuid.empty()) d.state=std::any_of(scene.missing_model_instances().begin(),scene.missing_model_instances().end(),
            [&](const auto& pending){return pending.game_object_id==t.object;})?ModelComponentDisplay::State::Missing:ModelComponentDisplay::State::Loading;
        return d;
    }
    d.has_runtime=true;d.nodes=model->nodes().size();d.progress=model->initial_load_progress();
    d.complete_lod0=model->initial_coverage_mode()==InitialCoverageMode::CompleteLod0;
    d.state=model->render_ready()?ModelComponentDisplay::State::Ready:
        model->initial_load_state()==ModelInitialLoadState::Failed?ModelComponentDisplay::State::Failed:
        model->initial_load_state()==ModelInitialLoadState::Cancelled?ModelComponentDisplay::State::Cancelled:ModelComponentDisplay::State::Loading;
    for(const auto& [uuid,material]:model->materials()) {
        struct TextureSlot {const char* name;const AssetHandle* ref;sentwin::assets::DefaultTextureKind fallback;};
        using Kind=sentwin::assets::DefaultTextureKind;
        const TextureSlot slots[]{
            {"Base Color Texture",&material.base_color_texture_ref,Kind::BaseColor},{"Normal Texture",&material.normal_texture_ref,Kind::Normal},
            {"Metallic Texture",&material.metallic_texture_ref,Kind::Metallic},{"Roughness Texture",&material.roughness_texture_ref,Kind::Roughness},
            {"Occlusion Texture",&material.occlusion_texture_ref,Kind::Occlusion},{"Emissive Texture",&material.emissive_texture_ref,Kind::Emissive}};
        for(const auto& slot:slots) if(slot.ref->valid()&&slot.ref->uuid!=sentwin::assets::default_texture_uuid(slot.fallback)&&
            !assets.artifact_registry().contains_uuid(slot.ref->uuid))
            d.missing_textures.push_back({slot.name,slot.ref->uuid,sentwin::assets::default_texture_uuid(slot.fallback),uuid});
    }
    return d;
}
std::optional<MeshRendererComponentDisplay> InspectorResourceController::read_mesh(const Scene& scene,const InspectorResourceTarget& t,const EditorCommandScope& scope) {
    if(!scoped(t,scope)||(t.kind!=InspectorResourceKind::Material&&t.kind!=InspectorResourceKind::Mesh))return {};
    const auto* object=scene.game_object(t.object);const auto* c=object?object->component<MeshRendererComponent>():nullptr;
    if(!c)return {};
    MeshRendererComponentDisplay d;d.mesh_uuid=c->mesh().handle.uuid;d.material_uuid=c->material_ref().handle.uuid;
    d.status=scene.asset_manager().material_status(d.material_uuid);
    d.missing_mesh=!d.mesh_uuid.empty()&&(!c->mesh().asset||c->mesh().asset->handle().uuid!=d.mesh_uuid);
    d.missing_material=d.status.state==sentwin::assets::MaterialResourceState::MaterialMissing;
    if(c->material_ref().asset) {d.material_name=c->material_ref().asset->name;d.default_material=c->material_ref().asset->handle.uuid=="material:default"||c->material_ref().asset->handle.uuid=="material:missing";}
    if(const auto path=scene.asset_manager().reference_source_path(d.material_uuid))d.material_path=path->string();
    d.material=c->material_ref().asset?c->material_ref().asset->material:c->material();return d;
}
std::optional<InspectorUIResourceDisplay> InspectorResourceController::read_ui_resource(const Scene& scene,const InspectorResourceTarget& t,const EditorCommandScope& scope){
    if(!scoped(t,scope)||!ui_resource(t.kind))return {};
    const auto value=read_property(scene,t.object,ui_component(t.kind),ui_property(t.kind));if(!value.success||!value.value)return {};
    InspectorUIResourceDisplay d;
    if(t.kind==InspectorResourceKind::UITexture){const auto* id=std::get_if<ComponentAssetUuid>(&*value.value);if(!id)return {};d.uuid=id->uuid;}
    else {const auto* id=std::get_if<std::string>(&*value.value);if(!id)return {};d.uuid=*id;}
    const auto* entry=scene.asset_manager().asset_registry().find_by_uuid(d.uuid);d.known=entry!=nullptr;
    d.missing=!d.uuid.empty()&&(!entry||entry->missing||entry->type!=resource_type(t.kind));
    d.label=d.uuid.empty()?(t.kind==InspectorResourceKind::UITexture?"None":"Default (Inter)"):
        d.missing?(t.kind==InspectorResourceKind::UITexture?"Missing Texture":"Missing Font (default fallback)"):
        sentwin::core::path_to_utf8(entry->relative_path.filename());return d;
}
std::vector<PickerItem> InspectorResourceController::picker_items(const Scene& scene,InspectorResourceKind kind) {
    using sentwin::assets::AssetType;
    const auto& assets=scene.asset_manager();const auto type=resource_type(kind);
    std::vector<PickerItem> result;
    if(ui_resource(kind))result.push_back({"action:none",kind==InspectorResourceKind::UIFont?"Default (Inter)":i18n::text("None"),{},{},true,{}});
    for(const auto& entry:(kind==InspectorResourceKind::Model?assets.artifact_registry().entries():assets.asset_registry().entries())) {
        if(entry.type!=type)continue;auto path=entry.relative_path;
        if(kind==InspectorResourceKind::Model) {
            const auto source=assets.reference_source_path(entry.handle.uuid);if(!source)continue;
            path=source->lexically_relative(assets.project_context().assets_root);
            if(path.empty()||path.is_absolute()||*path.begin()=="..")continue;
        }
        result.push_back({entry.handle.uuid,sentwin::core::path_to_utf8(path.filename()),sentwin::core::path_to_utf8(path),
            sentwin::core::path_to_utf8(path.parent_path()),!entry.missing,entry.missing?i18n::text("Missing Asset"):""});
    }return result;
}
InspectorEditResult InspectorResourceController::bind(Scene& scene,EditorCommandStack& stack,EditorEditSession& session,EditorCommandContext& context,
    const InspectorResourceTarget& t,const std::string& uuid,bool editable) {
    if(!allowed(scene,t,context,stack,editable))return {unavailable()};
    if(ui_resource(t.kind)){
        const auto display=read_ui_resource(scene,t,context.command_scope());if(!display)return {unavailable()};
        if(display->uuid==uuid)return {};
        if(const auto* entry=scene.asset_manager().asset_registry().find_by_uuid(uuid);entry&&entry->type!=resource_type(t.kind))return {unavailable()};
        const ComponentPropertyValue after=t.kind==InspectorResourceKind::UITexture?ComponentPropertyValue{ComponentAssetUuid{ComponentAssetReferenceKind::Texture,uuid}}:ComponentPropertyValue{uuid};
        const auto valid=validate_property_value(scene,t.object,ui_component(t.kind),ui_property(t.kind),after);
        if(!valid.success)return {EditorCommandResult::failed(valid.error,EditorCommandError::InvalidProperty)};
        auto result=InspectorEditController::finish_active(&scene,stack,session,context);if(!result.command.success)return result;
        if(!allowed(scene,t,context,stack,editable)){result.command=unavailable();return result;}
        const auto before=read_property(scene,t.object,ui_component(t.kind),ui_property(t.kind));if(!before.value){result.command=unavailable();return result;}
        result.command=stack.execute(std::make_unique<ComponentPropertyCommand>(context.project_id,context.scene_id,context.scene_generation,t.object,
            ui_component(t.kind),ui_property(t.kind),*before.value,after,t.kind==InspectorResourceKind::UIFont?"ui-text-font:"+t.object.value():std::string{}),context);
        return result;
    }
    const auto slot=slot_for(t);const auto before=read_asset_reference(scene,t.object,*slot);
    if(t.kind==InspectorResourceKind::ModelMaterial&&!uuid.empty()) {
        const auto* model=scene.game_object(t.object)->component<ModelComponent>();
        if(!model->runtime_instance()||!model->runtime_instance()->material_slot(t.stable_slot_id))return {unavailable()};
    }
    if(!before.value)return {unavailable()};
    if(before.value->uuid==uuid)return {};
    auto result=InspectorEditController::finish_active(&scene,stack,session,context);
    if(!result.command.success)return result;
    // Finishing another edit may change the target. Never use its old address or Before.
    if(!allowed(scene,t,context,stack,editable)) {result.command=unavailable();return result;}
    if(t.kind==InspectorResourceKind::ModelMaterial&&!uuid.empty()) {
        const auto* model=scene.game_object(t.object)->component<ModelComponent>();
        if(!model->runtime_instance()||!model->runtime_instance()->material_slot(t.stable_slot_id)){result.command=unavailable();return result;}
    }
    const auto current=read_asset_reference(scene,t.object,*slot);if(!current.value){result.command=unavailable();return result;}
    std::unique_ptr<IEditorCommand> command;
    const AssetReferenceValue after{uuid};
    if(t.kind==InspectorResourceKind::Model)command=std::make_unique<SetModelReferenceCommand>(context.project_id,context.scene_id,context.scene_generation,t.object,*slot,*current.value,after);
    else if(t.kind==InspectorResourceKind::Mesh)command=std::make_unique<SetMeshReferenceCommand>(context.project_id,context.scene_id,context.scene_generation,t.object,*slot,*current.value,after);
    else command=std::make_unique<SetMaterialReferenceCommand>(context.project_id,context.scene_id,context.scene_generation,t.object,*slot,*current.value,after);
    result.command=stack.execute(std::move(command),context);return result;
}
InspectorEditResult InspectorResourceController::assign_path(Scene& scene,EditorCommandStack& stack,EditorEditSession& session,EditorCommandContext& context,
    const InspectorResourceTarget& t,const std::filesystem::path& path,bool editable,const std::string& expected_uuid) {
    if(!allowed(scene,t,context,stack,editable))return {unavailable()};
    std::string error;
    if(t.kind==InspectorResourceKind::Model) {
        sentwin::assets::ModelSourceMeta meta;
        if(!sentwin::assets::load_model_source_meta(sentwin::assets::model_meta_path(path),meta,&error)||meta.model_artifact_uuid.empty())
            return {EditorCommandResult::failed("Cannot bind Model: "+error)};
        if(!expected_uuid.empty() && meta.model_artifact_uuid!=expected_uuid)return {unavailable()};
        return bind(scene,stack,session,context,t,meta.model_artifact_uuid,editable);
    }
    if(t.kind!=InspectorResourceKind::Material&&t.kind!=InspectorResourceKind::ModelMaterial)return {unavailable()};
    const auto relative=path.lexically_normal().lexically_relative(scene.asset_manager().project_context().assets_root.lexically_normal());
    const auto* entry=scene.asset_manager().asset_registry().find_by_path(relative);
    if(relative.empty()||relative.is_absolute()||*relative.begin()==".."||!entry||entry->missing||
        entry->type!=sentwin::assets::AssetType::Material||(!expected_uuid.empty()&&entry->handle.uuid!=expected_uuid))return {unavailable()};
    // Binding an already displayed shared asset must not replace an unsaved
    // preview with its older disk content.
    if(scene.asset_manager().loaded_material_asset(entry->handle.uuid))return bind(scene,stack,session,context,t,entry->handle.uuid,editable);
    MaterialAsset material;
    if(!MaterialAssetSerializer::load(path,material,&error))return {EditorCommandResult::failed("Cannot bind Material: "+error)};
    if(material.handle.uuid!=entry->handle.uuid)return {unavailable()};
    if(!scene.asset_manager().register_material_asset(material))return {EditorCommandResult::failed("Cannot register Material")};
    return bind(scene,stack,session,context,t,material.handle.uuid,editable);
}
InspectorEditResult InspectorResourceController::choose(Scene& scene,EditorCommandStack& stack,EditorEditSession& session,EditorCommandContext& context,
    const InspectorResourceTarget& t,const std::string& uuid,bool editable) {
    if(!allowed(scene,t,context,stack,editable))return {unavailable()};
    if(ui_resource(t.kind)&&uuid=="action:none")return bind(scene,stack,session,context,t,{},editable);
    const auto& assets=scene.asset_manager();
    const auto* entry=t.kind==InspectorResourceKind::Model?assets.artifact_registry().find_by_uuid(uuid):assets.asset_registry().find_by_uuid(uuid);
    const auto type=resource_type(t.kind);
    if(!entry||entry->missing||entry->type!=type)return {unavailable()};
    if(t.kind==InspectorResourceKind::Mesh||ui_resource(t.kind))return bind(scene,stack,session,context,t,uuid,editable);
    const auto path=assets.reference_source_path(uuid);if(!path)return {unavailable()};
    return assign_path(scene,stack,session,context,t,*path,editable,uuid);
}
InspectorEditResult InspectorResourceController::drop(Scene& scene,EditorCommandStack& stack,EditorEditSession& session,EditorCommandContext& context,
    const InspectorResourceTarget& t,const std::vector<char>& payload,std::optional<uint64_t> project_generation,bool editable) {
    if(!allowed(scene,t,context,stack,editable))return {unavailable()};
    if(t.kind==InspectorResourceKind::Model) {
        if(!project_generation)return {unavailable()};
        const auto drag=read_model_asset_drag(payload.data(),payload.size(),context.project_id,*project_generation,context.scene_generation);
        if(!drag)return {unavailable()};
        const auto path=resolve_model_drop_source(drag->source.data(),scene.asset_manager().persistent_artifact_registry().entries(),scene.asset_manager().project_context().assets_root);
        if(!path||!is_model_source(*path))return {unavailable()};
        return assign_path(scene,stack,session,context,t,*path,editable,drag->source.data());
    }
    if((t.kind!=InspectorResourceKind::Material&&t.kind!=InspectorResourceKind::ModelMaterial&&!ui_resource(t.kind))||payload.size()<2||payload.back()!=0||
        std::memchr(payload.data(),0,payload.size()-1))return {unavailable()};
    const std::filesystem::path path(payload.data());
    // Legacy material payload is a path, not a scoped ABI: require current project registry ownership.
    const auto relative=path.lexically_normal().lexically_relative(scene.asset_manager().project_context().assets_root.lexically_normal());
    const auto* entry=scene.asset_manager().asset_registry().find_by_path(relative);
    if(relative.empty()||relative.is_absolute()||*relative.begin()==".."||!entry||entry->missing||entry->type!=resource_type(t.kind))return {unavailable()};
    if(ui_resource(t.kind))return bind(scene,stack,session,context,t,entry->handle.uuid,editable);
    return assign_path(scene,stack,session,context,t,path,editable,entry->handle.uuid);
}
EditorCommandResult InspectorResourceController::apply_material_values(Scene& scene,const InspectorResourceTarget& t,const EditorCommandScope& scope,
    const std::string& expected_uuid,const Material& value,bool editable) {
    // Retained compatibility entry point, not a second unsaved asset editor.
    return EditorCommandResult::failed("Edit shared Material content in Project Inspector",EditorCommandError::InvalidProperty);
}
}
