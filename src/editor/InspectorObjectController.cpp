#include "InspectorObjectController.h"
#include "InspectorComponentMenu.h"
#include "ScriptInspectorController.h"
#include "AddComponentCommand.h"
#include "RemoveComponentCommand.h"
#include "GameObjectPropertyCommands.h"
#include "EditorI18n.h"
#include "../runtime/RuntimeBehaviorRegistry.h"
#include "../scene/Scene.h"
#include <algorithm>
namespace sentwin::editor {
namespace {
bool allowed(const InspectorObjectTarget& target, const EditorCommandStack& stack,
    const EditorCommandContext& context, bool editable) {
    return editable && target.scope.valid() && target.scope == context.command_scope() &&
        stack.current_command_scope() == target.scope && stack.accepting_commands();
}
}
InspectorEditResult InspectorObjectController::set_active(Scene& scene, EditorCommandStack& stack,
    EditorEditSession& session, EditorCommandContext& context, const InspectorObjectTarget& target,
    bool active, bool editable) {
    if (!allowed(target, stack, context, editable) || !scene.game_object(target.object))
        return {EditorCommandResult::failed("Expired or read-only Inspector Active target")};
    auto result = InspectorEditController::finish_active(&scene, stack, session, context);
    if (!result.command.success) return result;
    const auto* object = scene.game_object(target.object);
    result.command = object ? stack.execute(std::make_unique<SetGameObjectActiveCommand>(
        context.scene_id, target.object, object->active(), active), context)
        : EditorCommandResult::failed("Inspector object missing after edit completion");
    return result;
}
InspectorEditResult InspectorObjectController::set_layer(Scene& scene, EditorCommandStack& stack,
    EditorEditSession& session, EditorCommandContext& context, const InspectorObjectTarget& target,
    uint8_t layer, bool editable) {
    if (!allowed(target, stack, context, editable) || layer > 31 || !scene.game_object(target.object))
        return {EditorCommandResult::failed("Expired or invalid Inspector Layer target")};
    auto result = InspectorEditController::finish_active(&scene, stack, session, context);
    if (!result.command.success) return result;
    const auto* object = scene.game_object(target.object);
    result.command = object ? stack.execute(std::make_unique<SetGameObjectLayerCommand>(
        context.scene_id, target.object, object->layer(), layer), context)
        : EditorCommandResult::failed("Inspector object missing after edit completion");
    return result;
}
std::vector<PickerItem> InspectorObjectController::component_items(const Scene& scene,const GameObjectId& id,
    const sentwin::runtime::RuntimeBehaviorRegistry* behaviors,const ScriptInspectorController* scripts) {
    using namespace sentwin::editor;
    auto* target = scene.game_object(id);
    if (!target) return {};
    auto& object = *target;
        std::vector<ComponentType> existing;
        for (const auto& descriptor : component_descriptors())
            if (object.has_component(descriptor.component_type)) existing.push_back(descriptor.component_type);
        std::vector<PickerItem> items;
        for (const auto& entry : build_inspector_component_menu(existing, {})) {
            if (!entry.descriptor || entry.descriptor->component_type == ComponentType::Behavior) continue;
            items.push_back({"component:" + std::to_string(static_cast<unsigned>(entry.descriptor->stable_type_id)),
                i18n::text(std::string(entry.descriptor->display_name).c_str()),
                std::string(entry.descriptor->display_name), std::string(entry.descriptor->category),
                entry.enabled(), i18n::text(entry.unavailable_reason.c_str())});
        }
        const auto behavior_constraint = can_add_component(existing, ComponentType::Behavior);
        for (const auto* descriptor : behaviors?behaviors->descriptors():std::vector<const sentwin::runtime::RuntimeBehaviorDescriptor*>{}) {
            if (!descriptor) continue;
            items.push_back({"behavior:" + descriptor->stable_behavior_type_id.value, descriptor->display_name,
                descriptor->category, "Runtime Behaviors", behavior_constraint.allowed(),
                component_constraint_reason(behavior_constraint)});
        }
        if (const auto* registry = &scene.asset_manager().asset_registry()) {
            for (const auto* type : scripts?scripts->manifest().available_types(*registry):std::vector<const ScriptInspectorType*>{}) {
                const auto source = std::find_if(type->source_asset_uuids.begin(), type->source_asset_uuids.end(),
                    [&](const auto& uuid) {
                        const auto* entry = registry->find_by_uuid(uuid);
                        return entry && !entry->missing && entry->type == sentwin::assets::AssetType::CSharpScript;
                    });
                if (source == type->source_asset_uuids.end()) continue;
                items.push_back({"script:" + type->type_id, type->type_name, *source, i18n::text("C# Scripts"),
                    !object.has_component(ComponentType::Script), object.has_component(ComponentType::Script)
                        ? "Only one Script component is currently supported" : ""});
            }
        }
    return items;
}


InspectorEditResult InspectorObjectController::component(Scene& scene,EditorCommandStack& stack,EditorEditSession& session,
    EditorCommandContext& c,const InspectorComponentRequest& request,const sentwin::runtime::RuntimeBehaviorRegistry* behaviors,
    const ScriptInspectorController* scripts,bool editable) {
    if(!editable||request.scope!=c.command_scope()||stack.current_command_scope()!=request.scope||!stack.accepting_commands())
        return {EditorCommandResult::failed("Expired or read-only Inspector component target")};
    auto* object=scene.game_object(request.object);if(!object)return {EditorCommandResult::failed("Inspector object missing")};
    auto result=InspectorEditController::finish_active(&scene,stack,session,c);if(!result.command.success)return result;
    const auto rejected = [&](const char* error) {
        result.command = EditorCommandResult::failed(error);
        return result; // preserve a UI Editor drag cancellation from finish_active
    };
    object=scene.game_object(request.object);
    if(!object)return rejected("Inspector object missing after edit completion");
    if(request.kind==InspectorComponentRequest::Kind::Remove) {
        result.command=stack.execute(std::make_unique<RemoveComponentCommand>(c.project_id,c.scene_id,c.scene_generation,request.object,request.component),c);
        return result;
    }
    const auto& chosen=request.choice;
    std::vector<ComponentType> existing;
    for(const auto& descriptor:component_descriptors())if(object->has_component(descriptor.component_type))existing.push_back(descriptor.component_type);
    if(chosen.starts_with("script:")&&scripts) {
        if(object->has_component(ComponentType::Script))return rejected("Only one Script component is currently supported");
        const auto& registry=scene.asset_manager().asset_registry();
        for(const auto* type:scripts->manifest().available_types(registry)) {
            if(chosen!="script:"+type->type_id)continue;
            for(const auto& uuid:type->source_asset_uuids) {
                const auto* source=registry.find_by_uuid(uuid);
                if(source&&!source->missing&&source->type==sentwin::assets::AssetType::CSharpScript) {
                    auto edit=scripts->choose(scene,stack,session,c,{request.scope,request.object,scripts->epoch()},&registry,type->type_id+"|"+uuid,false,true);
                    edit.cancelled_ui_drag|=result.cancelled_ui_drag;return edit;
                }
            }
        }
    } else if(chosen.starts_with("behavior:")&&behaviors) {
        if(!can_add_component(existing,ComponentType::Behavior).allowed())return rejected("Behavior component unavailable");
        for(const auto* descriptor:behaviors->descriptors())if(descriptor&&chosen=="behavior:"+descriptor->stable_behavior_type_id.value) {
            sentwin::scene::BehaviorSnapshot snapshot;snapshot.behavior_type_id=descriptor->stable_behavior_type_id;snapshot.execution_order=descriptor->execution_order;
            for(const auto& property:descriptor->property_descriptors)snapshot.serialized_properties.push_back({property.property_id,property.default_value});
            result.command=stack.execute(std::make_unique<AddComponentCommand>(c.project_id,c.scene_id,c.scene_generation,request.object,ComponentType::Behavior,
                sentwin::scene::ComponentSnapshot{std::move(snapshot)}),c);return result;
        }
    } else for(const auto& descriptor:component_descriptors()) {
        if(chosen!="component:"+std::to_string(static_cast<unsigned>(descriptor.stable_type_id)))continue;
        if(!can_add_component(existing,descriptor.component_type).allowed())return rejected("Component constraint rejected add");
        result.command=stack.execute(std::make_unique<AddComponentCommand>(c.project_id,c.scene_id,c.scene_generation,request.object,descriptor.component_type),c);return result;
    }
    result.command=EditorCommandResult::failed("Inspector component choice is no longer available");return result;
}

}
