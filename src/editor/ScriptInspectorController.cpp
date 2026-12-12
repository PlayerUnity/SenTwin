#include "ScriptInspectorController.h"
#include "ComponentPropertyCommand.h"
#include "AddComponentCommand.h"
#include "EditorTransaction.h"
#include "../scene/Scene.h"
#include "../scene/ScriptComponent.h"
#include <algorithm>

namespace sentwin::editor {
namespace {
EditorCommandResult unavailable() { return EditorCommandResult::failed("Script target, property or published Manifest has expired",EditorCommandError::TargetMissing); }
std::string key(const GameObjectId& id, const std::string& property) { return "script-property:"+id.value()+":"+property; }
auto command(const EditorCommandContext& c,const GameObjectId& id,const std::string& property,
    const sentwin::scene::ScriptSnapshot& before,const sentwin::scene::ScriptSnapshot& after) {
    return std::make_unique<ComponentPropertyCommand>(c.project_id,c.scene_id,c.scene_generation,id,property,before,after,key(id,property));
}
}
bool ScriptInspectorController::refresh(const ScriptCompilationSnapshot& s,std::string_view project) {
    const bool accepted=s.project_uuid==project && !project.empty();
    const ScriptCompilationSnapshot next=accepted?s:ScriptCompilationSnapshot{};
    if(project_uuid_==project && published_.project_uuid==next.project_uuid &&
        published_.project_generation==next.project_generation && published_.compile_generation==next.compile_generation &&
        published_.manifest_path==next.manifest_path && published_.available==next.available) return false;
    project_uuid_=project; published_=next; ++epoch_; manifest_.clear(); error_.clear();
    if(next.available && !manifest_.load(next.manifest_path,&error_)) manifest_.clear();
    return true;
}
bool ScriptInspectorController::valid(const ScriptInspectorTarget& t,const EditorCommandStack& stack,const EditorCommandContext& c,bool editable) const {
    return editable && t.manifest_epoch==epoch_ && project_uuid_==c.project_id && t.scope.valid() &&
        t.scope==c.command_scope() && stack.current_command_scope()==c.command_scope() && stack.accepting_commands();
}
EditorCommandResult ScriptInspectorController::reconcile(const Scene* scene,EditorCommandStack& stack,EditorEditSession& session,
    EditorCommandContext& c,const GameObjectId& selected,bool editable,bool escape,bool focus_lost,bool modal) {
    if(!session.active()||session.descriptor().source!=EditorEditSource::Inspector||session.descriptor().component_type!=ComponentType::Script)
        return EditorCommandResult::no_change();
    const auto& d=session.descriptor();
    if(!scene||!editable||escape||d.project_uuid!=c.project_id||d.scene_id!=c.scene_id||d.scene_generation!=c.scene_generation)
        return session.cancel(c);
    const auto current=read(*scene,{c.command_scope(),d.game_object_id,0},c.command_scope());
    const auto* before=std::any_cast<sentwin::scene::ScriptSnapshot>(&d.before_value);
    if(!current||!before||before->script_asset_uuid!=current->script_asset_uuid||before->script_type_id!=current->script_type_id)
        return session.cancel(c);
    if(selected!=d.game_object_id||focus_lost||modal)return session.changed()?session.commit(stack,c):session.cancel(c);
    return EditorCommandResult::no_change();
}
std::optional<sentwin::scene::ScriptSnapshot> ScriptInspectorController::read(const Scene& scene,const ScriptInspectorTarget& t,const EditorCommandScope& scope) {
    if(!scope.valid() || t.scope!=scope) return {};
    const auto* object=scene.game_object(t.object);
    const auto* component=object?object->component<sentwin::scene::ScriptComponent>():nullptr;
    const auto value=component?sentwin::scene::capture_component_snapshot(*component):std::nullopt;
    return value?std::optional{std::get<sentwin::scene::ScriptSnapshot>(*value)}:std::nullopt;
}
InspectorEditResult ScriptInspectorController::apply(Scene& scene,EditorCommandStack& stack,EditorEditSession& session,
    EditorCommandContext& c,const ScriptInspectorEdit& edit,bool editable) const {
    const auto& e=edit.event; const auto& t=edit.target;
    if(!e.activated&&!e.changed&&!e.deactivated&&!e.enter&&!e.escape) return {};
    if(!valid(t,stack,c,editable)) return {unavailable()};
    const auto reject=[&]() {
        if(session.active()&&session.descriptor().source==EditorEditSource::Inspector&&
            session.descriptor().component_type==ComponentType::Script&&session.descriptor().game_object_id==t.object&&
            session.descriptor().project_uuid==c.project_id&&session.descriptor().scene_id==c.scene_id&&
            session.descriptor().scene_generation==c.scene_generation&&session.descriptor().merge_key==key(t.object,edit.property))session.cancel(c);
        return InspectorEditResult{unavailable()};
    };
    const auto live=read(scene,t,c.command_scope()); if(!live) return reject();
    auto after=*live;
    // A field intent can change only that field, never restore stale binding or
    // other values from an earlier frame. Preserve unknown serialized fields.
    if(edit.property=="enabled") after.enabled=edit.candidate.enabled;
    else {
        if(live->script_asset_uuid!=edit.candidate.script_asset_uuid || live->script_type_id!=edit.candidate.script_type_id) return reject();
        const auto* type=manifest_.find(live->script_asset_uuid,live->script_type_id);
        if(!type) return reject();
        const auto declared=std::find_if(type->properties.begin(),type->properties.end(),[&](const auto& p){return p.property_id==edit.property;});
        const auto value=std::find_if(edit.candidate.serialized_properties.begin(),edit.candidate.serialized_properties.end(),[&](const auto& p){return p.property_id==edit.property;});
        if(declared==type->properties.end()||value==edit.candidate.serialized_properties.end()||value->value.index()!=declared->default_value.index()) return reject();
        const auto stored=std::find_if(after.serialized_properties.begin(),after.serialized_properties.end(),[&](const auto& p){return p.property_id==edit.property;});
        if(stored!=after.serialized_properties.end()) {
            if(stored->value.index()!=declared->default_value.index()) return reject();
            stored->value=value->value;
        } else after.serialized_properties.push_back(*value);
    }
    InspectorEditResult result;
    if(e.discrete) {
        result=InspectorEditController::finish_active(&scene,stack,session,c); if(!result.command.success)return result;
        if(!sentwin::scene::script_snapshot_equal(*live,after)) result.command=stack.execute(command(c,t.object,edit.property,*live,after),c);
        return result;
    }
    if(e.activated) {
        result=InspectorEditController::finish_active(&scene,stack,session,c); if(!result.command.success)return result;
        const auto before=read(scene,t,c.command_scope()); if(!before)return {unavailable()};
        result.command=session.begin_edit({.project_uuid=c.project_id,.scene_id=c.scene_id,.scene_generation=c.scene_generation,
            .game_object_id=t.object,.component_type=ComponentType::Script,.merge_key=key(t.object,edit.property),
            .source=EditorEditSource::Inspector,.before_value=*before},command(c,t.object,edit.property,*before,*before),c);
        if(!result.command.success)return result;
    }
    const bool owns=session.active() && session.descriptor().source==EditorEditSource::Inspector &&
        session.descriptor().component_type==ComponentType::Script && session.descriptor().game_object_id==t.object &&
        session.descriptor().project_uuid==c.project_id && session.descriptor().scene_id==c.scene_id &&
        session.descriptor().scene_generation==c.scene_generation && session.descriptor().merge_key==key(t.object,edit.property);
    if(!owns)return result;
    if(e.escape){result.command=session.cancel(c);return result;}
    if(e.changed) {
        const auto* before=std::any_cast<sentwin::scene::ScriptSnapshot>(&session.descriptor().before_value);
        if(!before)return {unavailable()};
        result.command=session.preview_update(after,command(c,t.object,edit.property,*before,after),c);
        if(!result.command.success){session.cancel(c);return result;}
    }
    if(e.deactivated||e.enter) {
        const auto current=read(scene,t,c.command_scope());
        const auto* before=std::any_cast<sentwin::scene::ScriptSnapshot>(&session.descriptor().before_value);
        result.command=current&&before&&session.changed()&&!sentwin::scene::script_snapshot_equal(*current,*before)
            ?session.commit(stack,c):session.cancel(c);
    }
    return result;
}
std::optional<sentwin::scene::ScriptSnapshot> ScriptInspectorController::binding_snapshot(
    std::string_view project_uuid, const sentwin::assets::AssetRegistry& registry, std::string_view choice,
    const sentwin::scene::ScriptSnapshot& before) const {
    if (project_uuid != project_uuid_) return std::nullopt;
    for (const auto* type : manifest_.available_types(registry)) {
        for (const auto& source : type->source_asset_uuids) {
            const auto* asset = registry.find_by_uuid(source);
            if (choice == type->type_id + "|" + source && asset && !asset->missing &&
                asset->type == sentwin::assets::AssetType::CSharpScript)
                return bind_script_type(before, *type, source);
        }
    }
    return std::nullopt;
}

InspectorEditResult ScriptInspectorController::choose(Scene& scene,EditorCommandStack& stack,EditorEditSession& session,
    EditorCommandContext& c,const ScriptInspectorTarget& t,const sentwin::assets::AssetRegistry* registry,
    std::string_view choice,bool replace,bool editable) const {
    if(!valid(t,stack,c,editable) || !scene.game_object(t.object))return {unavailable()};
    const auto before=read(scene,t,c.command_scope()); if(before&&!replace)return {unavailable()};
    sentwin::scene::ScriptSnapshot after;
    if(choice=="action:none") { if(!before)return {};after=clear_script_binding(*before); }
    else {
        auto binding = registry ? binding_snapshot(c.project_id, *registry, choice, before.value_or(sentwin::scene::ScriptSnapshot{}))
            : std::nullopt;
        if (!binding) return {unavailable()};
        after = std::move(*binding);
    }
    auto result=InspectorEditController::finish_active(&scene,stack,session,c); if(!result.command.success)return result;
    const auto current=read(scene,t,c.command_scope());
    // finish_active may cancel a preview: bind against the resulting live value.
    if(current && before && !sentwin::scene::script_snapshot_equal(*current,*before)) {
        if(choice=="action:none")after=clear_script_binding(*current);
        else if(const auto* type=manifest_.find(after.script_asset_uuid,after.script_type_id)) after=bind_script_type(*current,*type,after.script_asset_uuid);
    }
    if(current) {
        if(!sentwin::scene::script_snapshot_equal(*current,after))result.command=stack.execute(command(c,t.object,"binding",*current,after),c);
    } else result.command=stack.execute(std::make_unique<AddComponentCommand>(c.project_id,c.scene_id,c.scene_generation,
        t.object,ComponentType::Script,sentwin::scene::ComponentSnapshot{after}),c);
    return result;
}
InspectorEditResult ScriptInspectorController::drop(Scene& scene,EditorCommandStack& stack,EditorEditSession& session,
    EditorCommandContext& c,const ScriptInspectorTarget& t,const sentwin::assets::AssetRegistry* registry,
    const std::filesystem::path& root,const std::filesystem::path& path,bool replace,bool editable) const {
    if(!valid(t,stack,c,editable))return {unavailable()};
    const auto relative=path.lexically_normal().lexically_relative(root.lexically_normal());
    if(!registry||relative.empty()||relative.is_absolute()||*relative.begin()=="..")return {unavailable()};
    const auto* entry=registry->find_by_path(relative);
    if(!entry||entry->missing||entry->type!=sentwin::assets::AssetType::CSharpScript)return {unavailable()};
    const auto* type=manifest_.unique_source_type(entry->handle.uuid,*registry);
    if(!type)return {EditorCommandResult::failed("Script not ready or source declares multiple types; choose a compiled type in Add Component")};
    return choose(scene,stack,session,c,t,registry,type->type_id+"|"+entry->handle.uuid,replace,editable);
}
}
