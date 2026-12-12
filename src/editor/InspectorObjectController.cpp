#include "InspectorObjectController.h"
#include "InspectorComponentMenu.h"
#include "ScriptInspectorController.h"
#include "AddComponentCommand.h"
#include "RemoveComponentCommand.h"
#include "EditorSelection.h"
#include "HierarchyCommandGroup.h"
#include "GameObjectPropertyCommands.h"
#include "EditorI18n.h"
#include "../runtime/RuntimeBehaviorRegistry.h"
#include "../scene/Scene.h"
#include <algorithm>
namespace sentwin::editor {
namespace {
using Kind = InspectorComponentRequest::Kind;

bool allowed(const InspectorObjectTarget& target, const EditorCommandStack& stack,
    const EditorCommandContext& context, bool editable) {
    return editable && target.scope.valid() && target.scope == context.command_scope() &&
        stack.current_command_scope() == target.scope && stack.accepting_commands();
}

std::string component_choice(const ComponentDescriptor& descriptor) {
    return "component:" + std::to_string(static_cast<unsigned>(descriptor.stable_type_id));
}

ComponentType choice_type(std::string_view choice) {
    if (choice.starts_with("script:")) return ComponentType::Script;
    if (choice.starts_with("behavior:")) return ComponentType::Behavior;
    for (const auto& descriptor : component_descriptors())
        if (choice == component_choice(descriptor)) return descriptor.component_type;
    return ComponentType::Unknown;
}

std::vector<ComponentType> existing_components(const GameObject& object) {
    std::vector<ComponentType> existing;
    for (const auto& descriptor : component_descriptors())
        if (object.has_component(descriptor.component_type)) existing.push_back(descriptor.component_type);
    return existing;
}

sentwin::scene::BehaviorSnapshot behavior_snapshot(const sentwin::runtime::RuntimeBehaviorDescriptor& descriptor) {
    sentwin::scene::BehaviorSnapshot snapshot;
    snapshot.behavior_type_id = descriptor.stable_behavior_type_id;
    snapshot.execution_order = descriptor.execution_order;
    for (const auto& property : descriptor.property_descriptors)
        snapshot.serialized_properties.push_back({property.property_id, property.default_value});
    return snapshot;
}

EditorCommandResult validate_component_batch(const Scene& scene, const std::vector<GameObjectId>& objects,
    ComponentType type, Kind kind) {
    for (const auto& id : objects) {
        const auto* object = scene.game_object(id);
        if (!object)
            return EditorCommandResult::failed(i18n::text("Selected object is no longer available."),
                EditorCommandStatus::TargetMissing);
        const auto reject = [&](std::string reason, EditorCommandStatus status) {
            return EditorCommandResult::failed(std::move(reason) + " · " + object->name(), status);
        };
        if (scene.prefab_instance_link(id))
            return reject(i18n::text("Prefab instance structure is read-only."), EditorCommandStatus::InvalidProperty);
        const auto existing = existing_components(*object);
        const auto constraint = kind == Kind::Add ? can_add_component(existing, type)
            : can_remove_component(existing, type);
        if (!constraint.allowed()) {
            std::string reason = i18n::text(component_constraint_reason(constraint).c_str());
            if (constraint.related_type != type) {
                if (const auto* related = find_component_descriptor(constraint.related_type))
                    reason += " (" + std::string(i18n::text(std::string(related->display_name).c_str())) + ")";
            }
            return reject(std::move(reason), constraint.code == ComponentConstraintCode::ComponentMissing
                ? EditorCommandStatus::ComponentMissing : EditorCommandStatus::InvalidProperty);
        }
        if (kind == Kind::Remove) {
            std::string error;
            const auto snapshot = sentwin::scene::capture_component_snapshot(*object->component(type), &error);
            if (!snapshot)
                return reject(std::move(error), EditorCommandStatus::InvalidSnapshot);
            const auto valid = sentwin::scene::validate_component_snapshot(*snapshot);
            if (!valid.success) return reject(valid.error, EditorCommandStatus::InvalidSnapshot);
        }
    }
    return EditorCommandResult::ok();
}

// Scene chooses a fallback when a current Camera or Directional Light is removed.
// Compensating component commands restore the data but can leave that fallback selected.
struct ComponentSceneState {
    std::optional<CameraObject> camera;
    std::optional<LightObject> light;

    ComponentSceneState() = default;
    ComponentSceneState(const Scene& scene, ComponentType type) {
        if (type == ComponentType::Camera) camera = scene.game_camera();
        if (type == ComponentType::DirectionalLight) light = scene.directional_light();
    }
    void restore(Scene& scene) const {
        if (camera) scene.game_camera() = *camera;
        if (light) scene.directional_light() = *light;
    }
};

class InspectorComponentBatchCommand final : public IEditorCommand {
public:
    InspectorComponentBatchCommand(const InspectorComponentBatchRequest& request, ComponentType type,
        std::vector<std::unique_ptr<IEditorCommand>> commands)
        : objects_(request.objects), type_(type), kind_(request.kind),
          group_(kind_ == Kind::Add ? "Add Components" : "Remove Components",
              request.scope.scene_identity, std::move(commands)) {}

    const EditorCommandMetadata& metadata() const noexcept override { return group_.metadata(); }
    std::string diagnostic_target_id() const override { return group_.diagnostic_target_id(); }
    std::size_t estimated_memory_bytes() const noexcept override {
        std::size_t bytes = sizeof(*this) - sizeof(group_) + group_.estimated_memory_bytes() +
            objects_.capacity() * sizeof(GameObjectId);
        for (const auto& id : objects_) bytes += id.value().capacity();
        return bytes;
    }
    EditorCommandResult execute(EditorCommandContext& context) override {
        return run(context, kind_, &HierarchyCommandGroup::execute, &before_execute_);
    }
    EditorCommandResult undo(EditorCommandContext& context) override {
        return run(context, kind_ == Kind::Add ? Kind::Remove : Kind::Add, &HierarchyCommandGroup::undo);
    }
    EditorCommandResult redo(EditorCommandContext& context) override {
        return run(context, kind_, &HierarchyCommandGroup::redo);
    }
    EditorCommandResult rollback_unrecorded(EditorCommandContext& context) override {
        auto result = undo(context);
        if (result.changed()) {
            if (auto* scene = resolve_scene(context)) before_execute_.restore(*scene);
        }
        return result;
    }

private:
    static Scene* resolve_scene(const EditorCommandContext& context) {
        auto* target = dynamic_cast<IInspectorComponentBatchResolver*>(context.target_resolver);
        return target ? target->scene_for_component_batch() : nullptr;
    }
    EditorCommandResult run(EditorCommandContext& context, Kind kind,
        EditorCommandResult (HierarchyCommandGroup::*action)(EditorCommandContext&),
        ComponentSceneState* before_execute = nullptr) {
        if (auto checked = validate_command_scope(command_scope(), context.command_scope()); !checked.success)
            return checked;
        auto* scene = resolve_scene(context);
        if (!scene)
            return EditorCommandResult::failed("Component batch Scene is unavailable or read-only",
                EditorCommandStatus::InvalidProperty);
        if (auto checked = validate_component_batch(*scene, objects_, type_, kind); !checked.success)
            return checked;
        const ComponentSceneState before(*scene, type_);
        auto result = (group_.*action)(context);
        if (result.changed()) {
            if (before_execute) *before_execute = before;
            return result;
        }
        before.restore(*scene);
        if (result.success)
            return EditorCommandResult::failed("A component command did not complete; batch was rolled back",
                EditorCommandStatus::InvalidProperty);
        return result;
    }

    std::vector<GameObjectId> objects_;
    ComponentType type_;
    Kind kind_;
    HierarchyCommandGroup group_;
    ComponentSceneState before_execute_;
};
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
std::vector<PickerItem> InspectorObjectController::component_items(const Scene& scene, const GameObjectId& id,
    const sentwin::runtime::RuntimeBehaviorRegistry* behaviors, const ScriptInspectorController* scripts) {
    const auto* object = scene.game_object(id);
    if (!object) return {};
    const auto existing = existing_components(*object);
    std::vector<PickerItem> items;
    for (const auto& entry : build_inspector_component_menu(existing, {})) {
        if (!entry.descriptor || entry.descriptor->component_type == ComponentType::Behavior) continue;
        const std::string name(entry.descriptor->display_name);
        items.push_back({component_choice(*entry.descriptor), i18n::text(name.c_str()), name,
            std::string(entry.descriptor->category), entry.enabled(), i18n::text(entry.unavailable_reason.c_str())});
        const auto type = entry.descriptor->component_type;
        if (scene.is_generated_model_prefab_member(id) &&
            (type == ComponentType::Model ||
                (type == ComponentType::MeshRenderer && scene.generated_prefab_owns_mesh_renderer(id)))) {
            items.back().enabled = false;
            items.back().reason = "The Model Prefab owns the geometry on this node";
        }
    }
    if (behaviors) {
        const auto behavior_constraint = can_add_component(existing, ComponentType::Behavior);
        for (const auto* descriptor : behaviors->descriptors()) {
            if (!descriptor) continue;
            items.push_back({"behavior:" + descriptor->stable_behavior_type_id.value, descriptor->display_name,
                descriptor->category, "Runtime Behaviors", behavior_constraint.allowed(),
                component_constraint_reason(behavior_constraint)});
        }
    }
    if (scripts) {
        const auto& registry = scene.asset_manager().asset_registry();
        for (const auto* type : scripts->manifest().available_types(registry)) {
            const auto source = std::ranges::find_if(type->source_asset_uuids, [&](const auto& uuid) {
                const auto* entry = registry.find_by_uuid(uuid);
                return entry && !entry->missing && entry->type == sentwin::assets::AssetType::CSharpScript;
            });
            if (source == type->source_asset_uuids.end()) continue;
            const bool present = object->has_component(ComponentType::Script);
            items.push_back({"script:" + type->type_id, type->type_name, *source, i18n::text("C# Scripts"),
                !present, present ? "Only one Script component is currently supported" : ""});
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
    const auto existing = existing_components(*object);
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
            result.command=stack.execute(std::make_unique<AddComponentCommand>(c.project_id,c.scene_id,c.scene_generation,request.object,ComponentType::Behavior,
                sentwin::scene::ComponentSnapshot{behavior_snapshot(*descriptor)}),c);return result;
        }
    } else for(const auto& descriptor:component_descriptors()) {
        if(chosen!=component_choice(descriptor))continue;
        if (scene.is_generated_model_prefab_member(request.object) &&
            (descriptor.component_type == ComponentType::Model ||
                (descriptor.component_type == ComponentType::MeshRenderer &&
                    scene.generated_prefab_owns_mesh_renderer(request.object))))
            return rejected("The Model Prefab owns the geometry on this node");
        if(!can_add_component(existing,descriptor.component_type).allowed())return rejected("Component constraint rejected add");
        result.command=stack.execute(std::make_unique<AddComponentCommand>(c.project_id,c.scene_id,c.scene_generation,request.object,descriptor.component_type),c);return result;
    }
    result.command=EditorCommandResult::failed("Inspector component choice is no longer available");return result;
}

std::vector<PickerItem> InspectorObjectController::batch_component_items(const Scene& scene,
    const std::vector<GameObjectId>& objects, Kind kind,
    const sentwin::runtime::RuntimeBehaviorRegistry* behaviors, const ScriptInspectorController* scripts) {
    if (objects.size() < 2) return {};
    std::vector<PickerItem> items;
    if (kind == Kind::Add) {
        // The single-object picker provides identity, labels and configured candidates.
        // Availability below is always recalculated from the full selection.
        const auto source = std::ranges::find_if(objects, [&](const auto& id) { return scene.game_object(id); });
        if (source != objects.end()) items = component_items(scene, *source, behaviors, scripts);
    } else {
        for (const auto& descriptor : component_descriptors()) {
            if (!std::ranges::any_of(objects, [&](const auto& id) {
                    const auto* object = scene.game_object(id);
                    return object && object->has_component(descriptor.component_type);
                })) continue;
            const std::string name(descriptor.display_name);
            items.push_back({component_choice(descriptor), i18n::text(name.c_str()), name,
                std::string(descriptor.category)});
        }
    }
    for (auto& item : items) {
        auto checked = validate_component_batch(scene, objects, choice_type(item.id), kind);
        item.enabled = checked.success;
        item.reason = std::move(checked.error);
    }
    return items;
}

InspectorEditResult InspectorObjectController::batch_component(Scene& scene, const EditorSelection& selection,
    EditorCommandStack& stack, EditorEditSession& session, EditorCommandContext& context,
    const InspectorComponentBatchRequest& request, const sentwin::runtime::RuntimeBehaviorRegistry* behaviors,
    const ScriptInspectorController* scripts, bool editable) {
    const auto current = [&] {
        return editable && request.scope.valid() && request.scope == context.command_scope() &&
            request.scope == stack.current_command_scope() && stack.accepting_commands() &&
            !stack.dangerous_operations_blocked() &&
            request.objects.size() > 1 && !selection.model_node() &&
            request.selection_serial == selection.change_serial() && request.objects == selection.selected_ids();
    };
    if (!current())
        return {EditorCommandResult::failed("Expired or read-only Inspector component selection")};
    auto result = InspectorEditController::finish_active(&scene, stack, session, context);
    if (!result.command.success) return result;
    const auto rejected = [&](std::string error) {
        result.command = EditorCommandResult::failed(std::move(error), EditorCommandStatus::InvalidProperty);
        return result;
    };
    if (!current()) return rejected("Inspector component selection changed during edit completion");
    const ComponentType type = choice_type(request.choice);
    result.command = validate_component_batch(scene, request.objects, type, request.kind);
    if (!result.command.success) return result;

    std::optional<sentwin::scene::ComponentSnapshot> initial;
    if (request.kind == Kind::Add) {
        const auto choices = component_items(scene, request.objects.front(), behaviors, scripts);
        const auto chosen = std::ranges::find(choices, request.choice, &PickerItem::id);
        if (chosen == choices.end()) return rejected("Inspector component choice is no longer available");
        if (request.choice.starts_with("behavior:")) {
            const auto* descriptor = behaviors ? behaviors->find({request.choice.substr(9)}) : nullptr;
            if (!descriptor) return rejected("Inspector Behavior is no longer available");
            initial = behavior_snapshot(*descriptor);
        } else if (request.choice.starts_with("script:")) {
            const auto script = scripts ? scripts->binding_snapshot(context.project_id, scene.asset_manager().asset_registry(),
                request.choice.substr(7) + "|" + chosen->detail) : std::nullopt;
            if (!script) return rejected("Inspector Script is no longer available");
            initial = *script;
        }
        if (initial) {
            const auto valid = sentwin::scene::validate_component_snapshot(*initial);
            if (!valid.success) return rejected(valid.error);
        }
    } else if (!request.choice.starts_with("component:")) {
        return rejected("Invalid Inspector Remove Component choice");
    }

    std::vector<std::unique_ptr<IEditorCommand>> commands;
    commands.reserve(request.objects.size());
    for (const auto& id : request.objects) {
        if (request.kind == Kind::Add)
            commands.push_back(std::make_unique<AddComponentCommand>(context.project_id, context.scene_id,
                context.scene_generation, id, type, initial));
        else
            commands.push_back(std::make_unique<RemoveComponentCommand>(context.project_id, context.scene_id,
                context.scene_generation, id, type));
    }
    result.command = stack.execute(std::make_unique<InspectorComponentBatchCommand>(request, type, std::move(commands)), context);
    return result;
}

}
