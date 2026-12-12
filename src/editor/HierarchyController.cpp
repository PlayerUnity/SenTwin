#include "HierarchyController.h"
#include "EditorHierarchyFilter.h"
#include "EditorCommandStack.h"
#include "EditorTransaction.h"
#include "CreateGameObjectCommand.h"
#include "DeleteGameObjectCommand.h"
#include "DuplicateGameObjectCommand.h"
#include "GameObjectPropertyCommands.h"
#include "BatchReparentGameObjectsCommand.h"
#include "HierarchyCommandGroup.h"
#include "InstantiatePrefabCommand.h"
#include "../assets/prefab/ModelPrefabVariant.h"
#include "../assets/prefab/PrefabAssetSerializer.h"
#include "../assets/model/ModelPrefabData.h"
#include "../scene/PrefabInstantiationService.h"
#include "../scene/PrefabInstanceSyncService.h"
#include "../scene/Scene.h"
#include "../scene/CameraComponent.h"
#include "../scene/DirectionalLightComponent.h"
#include "../scene/ModelComponent.h"
#include "../scene/UICanvasComponent.h"
#include "../scene/TransformComponent.h"
#include "../core/Log.h"

namespace sentwin::editor {
namespace {
EditorCommandResult unavailable() { return EditorCommandResult::failed("Hierarchy target or scope is unavailable", EditorCommandError::TargetMissing); }
bool allowed(const EditorCommandStack& stack, const EditorCommandContext& context) {
    return context.command_scope().valid() && stack.accepting_commands() &&
        context.command_scope() == stack.current_command_scope();
}
bool protected_object(const GameObject& object) {
    return object.component<CameraComponent>() || object.component<DirectionalLightComponent>();
}
}
void HierarchyController::reset() { anchor_ = {}; clipboard_.clear(); clipboard_scope_ = {}; clear_name_edit(); }
void HierarchyController::clear_name_edit() { name_target_ = {}; name_before_.clear(); name_changed_ = false; }
bool HierarchyController::owns_name_edit(const EditorEditSession& session) const {
    return session.active() && name_target_.valid() &&
        session.descriptor().source == EditorEditSource::Inspector &&
        session.descriptor().game_object_id == name_target_ &&
        session.descriptor().component_type == ComponentType::Unknown &&
        session.descriptor().merge_key == "game-object-name:" + name_target_.value();
}
EditorCommandResult HierarchyController::prepare_name_edit(Scene& scene, EditorCommandStack& stack, EditorEditSession& session,
    EditorCommandContext& context, bool& cancelled_ui_drag) {
    cancelled_ui_drag = false;
    if (!session.active()) return EditorCommandResult::no_change();
    if (owns_name_edit(session)) {
        const auto target = name_target_;
        const auto* object = scene.game_object(target);
        return edit_name(scene, stack, session, context, target, {}, object ? object->name() : "",
            {.deactivated = true});
    }
    cancelled_ui_drag = session.descriptor().merge_key.starts_with("ui-rect-drag:");
    auto result = cancelled_ui_drag || !session.changed() ||
        session.descriptor().source == EditorEditSource::InspectorSelection
        ? session.cancel_edit(context) : session.commit_edit(stack, context);
    if (!result.success && session.active()) session.cancel_edit(context);
    if (!session.active()) clear_name_edit();
    return result;
}
EditorCommandResult HierarchyController::cancel_name_edit(EditorEditSession& session, EditorCommandContext& context) {
    auto result = owns_name_edit(session) ? session.cancel_edit(context) : EditorCommandResult::no_change();
    clear_name_edit(); return result;
}
void HierarchyController::validate_selection(const Scene* scene, EditorSelection& selection) {
    if (anchor_.valid() && (!scene || !scene->game_object(anchor_))) anchor_ = {};
    if (!scene) { selection.clear(); return; }
    const auto ids = selection.selected_ids();
    for (const auto& id : ids) if (!scene->game_object(id)) selection.remove(id);
    if (const auto node = selection.model_node()) {
        const auto* owner = scene->game_object(node->game_object_id);
        const auto* model = owner ? owner->component<ModelComponent>() : nullptr;
        const auto* instance = model ? model->runtime_instance() : nullptr;
        if (!instance || node->node_index >= instance->nodes().size() ||
            hierarchy_model_node_is_helper(instance->nodes(), node->node_index)) selection.clear();
    }
}
bool HierarchyController::click(const Scene& scene, EditorSelection& selection,
    const std::vector<GameObjectId>& order, const GameObjectId& target, bool ctrl, bool shift) {
    if (!scene.game_object(target)) return false;
    std::vector<GameObjectId> valid_order;
    for (const auto& id : order) if (scene.game_object(id)) valid_order.push_back(id);
    hierarchy_select_click(selection, valid_order, anchor_, target, ctrl, shift);
    return true;
}
bool HierarchyController::context_select(const Scene& scene, EditorSelection& selection, const GameObjectId& target) {
    if (!scene.game_object(target)) return false;
    hierarchy_select_context(selection, target); anchor_ = target; return true;
}
bool HierarchyController::select_source(const Scene& scene, EditorSelection& selection, const GameObjectId& owner, uint32_t node) {
    const auto* object = scene.game_object(owner);
    const auto* model = object ? object->component<ModelComponent>() : nullptr;
    const auto* instance = model ? model->runtime_instance() : nullptr;
    if (!instance || node >= instance->nodes().size() ||
        hierarchy_model_node_is_helper(instance->nodes(), node)) return false;
    selection.select_model_node(owner, node); anchor_ = {}; return true;
}
HierarchyNavigationResult HierarchyController::navigate(const std::vector<HierarchyNavigationRow>& rows,
    std::optional<size_t> current, HierarchyDirection direction, bool shift) const {
    auto result = hierarchy_navigate(rows, current, direction);
    if (shift && result.selected && (direction == HierarchyDirection::Up || direction == HierarchyDirection::Down)) {
        auto index = *result.selected;
        if (direction == HierarchyDirection::Down) while (index + 1 < rows.size() && rows[index].source) ++index;
        else while (index > 0 && rows[index].source) --index;
        result.selected = index;
    }
    return result;
}
bool HierarchyController::can_delete(const Scene* scene, const EditorSelection& selection) const {
    if (!scene || selection.empty() || selection.model_node()) return false;
    for (const auto& id : selection.selected_ids()) {
        const auto* object = scene->game_object(id);
        if (!object || protected_object(*object)) return false;
    }
    return true;
}
std::vector<GameObjectId> HierarchyController::delete_roots(const Scene& scene, const EditorSelection& selection) const {
    if (!can_delete(&scene, selection)) return {};
    return hierarchy_drag_roots(selection.selected_ids(), selection.selected_ids(), [&](const auto& id) {
        const auto* object = scene.game_object(id); return object ? object->parent_id() : GameObjectId{};
    });
}
bool HierarchyController::copy(const Scene& scene, const EditorSelection& selection, const EditorCommandScope& scope) {
    if (!scope.valid() || selection.empty() || selection.model_node()) return false;
    std::vector<sentwin::scene::GameObjectSubtreeSnapshot> captured;
    const auto roots = hierarchy_drag_roots(selection.selected_ids(), selection.selected_ids(), [&](const auto& id) {
        const auto* object = scene.game_object(id); return object ? object->parent_id() : GameObjectId{};
    });
    for (const auto& id : roots) {
        std::string error;
        auto snapshot = sentwin::scene::capture_subtree(scene, id, &error);
        if (!snapshot) { SENTWIN_WARN("Clipboard capture failed: {}", error); return false; }
        captured.push_back(std::move(*snapshot));
    }
    if (captured.empty()) return false;
    clipboard_ = std::move(captured); clipboard_scope_ = scope; return true;
}
bool HierarchyController::can_paste(const EditorCommandScope& scope) const {
    return scope.valid() && scope == clipboard_scope_ && !clipboard_.empty();
}
EditorCommandResult HierarchyController::paste(Scene& scene, EditorSelection& selection, EditorCommandStack& stack,
    EditorCommandContext& context, std::optional<GameObjectId> parent) {
    if (!allowed(stack, context) || selection.model_node() || !can_paste(context.command_scope())) return unavailable();
    GameObjectId parent_id;
    size_t index = scene.game_objects().size();
    if (const auto location = scene.query_hierarchy_location(selection.primary_id())) {
        parent_id = location->parent_id; index = location->sibling_index + 1;
    }
    if (parent) {
        if (parent->valid() && !scene.game_object(*parent)) return unavailable();
        parent_id = *parent; index = scene.game_objects().size();
    }
    std::vector<std::unique_ptr<IEditorCommand>> commands;
    for (const auto& snapshot : clipboard_) commands.push_back(std::make_unique<DuplicateGameObjectCommand>(
        context.project_id, context.scene_id, snapshot, parent_id, index++));
    std::unique_ptr<IEditorCommand> command;
    if (commands.size() == 1) command = std::move(commands.front());
    else command = std::make_unique<HierarchyCommandGroup>("Paste GameObjects", context.scene_id, std::move(commands));
    auto result = stack.execute(std::move(command), context); validate_selection(&scene, selection); return result;
}
EditorCommandResult HierarchyController::erase(Scene& scene, EditorSelection& selection, EditorCommandStack& stack,
    EditorCommandContext& context, const std::vector<GameObjectId>& ids) {
    if (!allowed(stack, context) || selection.model_node()) return unavailable();
    for (const auto& id : ids) {
        const auto* object = scene.game_object(id);
        if (!object || protected_object(*object)) return unavailable();
    }
    std::vector<GameObjectId> unique_ids;
    std::unordered_set<GameObjectId> seen;
    for (const auto& id : ids) if (seen.insert(id).second) unique_ids.push_back(id);
    const auto roots = hierarchy_drag_roots(unique_ids, unique_ids, [&](const auto& id) {
        const auto* object = scene.game_object(id);
        return object ? object->parent_id() : GameObjectId{};
    });
    if (roots.empty()) return ids.empty() ? EditorCommandResult::no_change() : unavailable();
    std::vector<std::unique_ptr<IEditorCommand>> commands;
    for (const auto& id : roots) commands.push_back(std::make_unique<DeleteGameObjectCommand>(context.scene_id, id));
    std::unique_ptr<IEditorCommand> command;
    if (commands.size() == 1) command = std::move(commands.front());
    else command = std::make_unique<HierarchyCommandGroup>("Delete GameObjects", context.scene_id, std::move(commands));
    auto result = stack.execute(std::move(command), context); validate_selection(&scene, selection); return result;
}
EditorCommandResult HierarchyController::duplicate(Scene& scene, EditorSelection& selection, EditorCommandStack& stack,
    EditorCommandContext& context, const GameObjectId& source) {
    const auto* object = scene.game_object(source);
    if (!allowed(stack, context) || selection.model_node() || !object || protected_object(*object)) return unavailable();
    return stack.execute(std::make_unique<DuplicateGameObjectCommand>(context.project_id, context.scene_id, source), context);
}
EditorCommandResult HierarchyController::create(Scene& scene, EditorSelection& selection, EditorCommandStack& stack,
    EditorCommandContext& context, GameObjectSnapshot snapshot) {
    if (!allowed(stack, context) || (snapshot.parent_id.valid() && !scene.game_object(snapshot.parent_id))) return unavailable();
    return stack.execute(std::make_unique<CreateGameObjectCommand>(context.scene_id, std::move(snapshot), selection.primary_id()), context);
}
EditorCommandResult HierarchyController::create_object(Scene& scene, EditorSelection& selection, EditorCommandStack& stack,
    EditorCommandContext& context, GameObjectSnapshotKind kind, const HierarchyCreateTarget& target,
    std::optional<PrimitiveMeshType> primitive) {
    if (!allowed(stack, context)) return unavailable();
    const auto valid = validate_hierarchy_create_target(target, context.command_scope(), [&](const auto& id){return scene.game_object(id) != nullptr;});
    if (!valid.success) return valid;
    if (kind == GameObjectSnapshotKind::Primitive && !primitive) return unavailable();
    if (kind == GameObjectSnapshotKind::UIEmpty || kind == GameObjectSnapshotKind::UIImage ||
        kind == GameObjectSnapshotKind::UIText || kind == GameObjectSnapshotKind::UIButton) {
        bool canvas = false; auto id = target.parent_id;
        for (size_t depth = 0; id.valid() && depth <= scene.game_objects().size(); ++depth) {
            const auto* object = scene.game_object(id); if (!object) break;
            if (object->component<UICanvasComponent>()) { canvas = true; break; } id = object->parent_id();
        }
        if (!canvas) return unavailable();
    }
    auto snapshot = scene.make_game_object_snapshot(kind, target.parent_id);
    if (primitive) {
        snapshot.primitive->type = *primitive;
        const char* name = "Cube";
        switch (*primitive) {
        case PrimitiveMeshType::Triangle: name="Triangle"; break;
        case PrimitiveMeshType::Quad: name="Quad"; break;
        case PrimitiveMeshType::Sphere: name="Sphere"; break;
        case PrimitiveMeshType::Capsule: name="Capsule"; break;
        case PrimitiveMeshType::Cylinder: name="Cylinder"; break;
        case PrimitiveMeshType::Plane: name="Plane"; break;
        default: break;
        }
        snapshot.name = scene.make_unique_game_object_name(name);
    }
    return create(scene, selection, stack, context, std::move(snapshot));
}
std::optional<HierarchyObjectDrag> HierarchyController::begin_drag(const Scene& scene, EditorSelection& selection,
    const GameObjectId& source, const EditorCommandScope& scope) {
    if (!scope.valid() || !scene.game_object(source) || selection.model_node()) return {};
    if (!selection.contains(source)) selection.select(source);
    std::vector<GameObjectId> order; std::unordered_set<GameObjectId> visited;
    const auto append = [&](auto&& self, const GameObjectId& id) -> void {
        const auto* object=scene.game_object(id); if(!object || !visited.insert(id).second) return;
        order.push_back(id); for(const auto& child:object->children()) self(self,child);
    };
    for(const auto& object:scene.game_objects()) if(object && !object->parent_id().valid()) append(append,object->id());
    auto roots=hierarchy_drag_roots(selection.selected_ids(),order,[&](const auto& id){
        const auto* object=scene.game_object(id);return object?object->parent_id():GameObjectId{};
    });
    if(roots.empty() || roots.size()>4096) return {};
    return HierarchyObjectDrag{scope,std::move(roots)};
}
HierarchyDropPreview HierarchyController::preview_drop(Scene& scene, const HierarchyObjectDrag& drag,
    const EditorCommandScope& scope, const GameObjectId& target, HierarchyReparentDropZone zone) {
    if (!scope.valid() || drag.scope != scope) return {{}, "Expired Project/Scene drag identity"};
    const auto* object=scene.game_object(target); size_t roots=0;
    for(const auto& item:scene.game_objects()) if(item && !item->parent_id().valid()) ++roots;
    auto drop=hierarchy_batch_drop(drag,target,zone,object?object->children().size():0,roots,
        [&](const auto& id){return scene.query_hierarchy_location(id);});
    if(!drop) return {{}, "Self, missing target or invalid hierarchy"};
    for (const auto& request : drop->requests)
        if (!scene.can_edit_model_prefab_hierarchy(request))
            return {{}, "Unpack the Model Prefab before changing inherited hierarchy"};
    for(const auto& request:drop->requests) if(!scene.can_reparent(request))
        return {{}, "Cannot preserve world Transform: cycle, singular Parent or non-TRS shear"};
    return {std::move(drop), {}};
}
EditorCommandResult HierarchyController::submit_drop(Scene& scene, EditorSelection& selection, EditorCommandStack& stack,
    EditorCommandContext& context, const HierarchyBatchDrop& drop) {
    if(!allowed(stack,context) || drop.scope!=context.command_scope() || selection.model_node()) return unavailable();
    if(!drop.changed || drop.requests.empty()) return EditorCommandResult::no_change();
    const auto count=scene.game_objects().size(), undo_before=stack.undo_count();
    std::vector<glm::mat4> worlds;
    for(const auto& request:drop.requests) {
        const auto* object=scene.game_object(request.object_id);
        const auto* transform=object?object->component<TransformComponent>():nullptr;
        if(!transform || !scene.can_reparent(request)) return unavailable();
        worlds.push_back(transform->world_transform());
    }
    std::unique_ptr<IEditorCommand> command;
    if(drop.requests.size()==1) command=std::make_unique<ReparentGameObjectCommand>(context.project_id,context.scene_id,context.scene_generation,drop.requests.front());
    else command=std::make_unique<BatchReparentGameObjectsCommand>(drop.scope,drop.requests);
    auto result=stack.execute(std::move(command),context);
    if(result.success) for(size_t i=0;i<drop.requests.size();++i) {
        const auto& id=drop.requests[i].object_id;
        const auto location=scene.query_hierarchy_location(id);
        const auto* object=scene.game_object(id);
        const auto* transform=object?object->component<TransformComponent>():nullptr;
        float error=0;
        if(transform) for(int c=0;c<4;++c) for(int r=0;r<4;++r) error=std::max(error,std::abs(worlds[i][c][r]-transform->world_transform()[c][r]));
        SENTWIN_TRACE("HierarchyDropResult ObjectId='{}' Parent='{}' Sibling={} WorldError={} ObjectsBefore={} ObjectsAfter={} UndoBefore={} UndoAfter={} Roots={}",
            id.value(),location?location->parent_id.value():"Missing",location?location->sibling_index:0,error,count,scene.game_objects().size(),undo_before,stack.undo_count(),drop.requests.size());
    }
    validate_selection(&scene,selection); return result;
}
EditorCommandResult HierarchyController::reparent(Scene& scene, EditorSelection& selection, EditorCommandStack& stack,
    EditorCommandContext& context, const sentwin::scene::GameObjectReparentRequest& request) {
    return submit_drop(scene,selection,stack,context,{context.command_scope(),{request},true});
}
EditorCommandResult HierarchyController::instantiate_prefab(Scene& scene, EditorSelection& selection, EditorCommandStack& stack,
    EditorCommandContext& context, const std::filesystem::path& path, const GameObjectId& parent) {
    if(!allowed(stack,context) || (parent.valid() && !scene.game_object(parent)) ||
        (path.extension()!=".prefab" && path.extension()!=".nprefab")) return unavailable();
    if (scene.is_generated_model_prefab_member(parent))
        return EditorCommandResult::failed("Unpack the Model Prefab before adding child objects");
    sentwin::scene::PrefabData prefab; std::string error;
    using namespace sentwin::assets;
    if (!PrefabAssetSerializer::load(path, prefab, &error)) {
        const auto ordinary_error = error;
        ModelPrefabVariant variant;
        auto& assets = scene.asset_manager();
        if (!PrefabAssetSerializer::load_variant(path, variant, &error)) return EditorCommandResult::failed(ordinary_error);
        std::error_code path_error;
        if (!std::filesystem::equivalent(path, model_variant_path(assets.asset_registry(),
                assets.project_context().assets_root, variant.asset), path_error) ||
            !resolve_model_prefab_variant(variant, assets.persistent_artifact_registry(),
                assets.project_context().artifact_root(), prefab, &error))
            return EditorCommandResult::failed(error.empty() ? "Prefab Variant UUID does not match the registry" : error);
        for (auto* object = scene.game_object(parent); object; object = scene.game_object(object->parent_id()))
            if (scene.prefab_instance_link(object->id()))
                return EditorCommandResult::failed("Nested Prefab Variants are unsupported");
    }
    const auto index=parent.valid()?scene.game_object(parent)->children().size():scene.game_objects().size();
    auto prepared=sentwin::scene::PrefabInstantiationService::prepare(prefab,parent,index,std::nullopt,&error);
    if(!prepared) return EditorCommandResult::failed(error);
    if (!prefab.nested_models.empty() && !sentwin::scene::PrefabInstanceSyncService::prepare_nested_placement(
        prepared->snapshot, scene.asset_manager(), error)) return EditorCommandResult::failed(error);
    return stack.execute(std::make_unique<InstantiatePrefabCommand>(context.command_scope(),std::move(*prepared)),context);
}
EditorCommandResult HierarchyController::place_model(Scene& scene, EditorSelection& selection, EditorCommandStack& stack,
    EditorCommandContext& context, const std::string& uuid, const std::string& name,
    const ModelDropLocation& location, std::optional<glm::vec3> position) {
    if(!allowed(stack,context) || uuid.empty() || !can_place_model(scene,location,position)) return unavailable();
    const auto* parent=location.parent.valid()?scene.game_object(location.parent):nullptr;
    const auto* transform=parent?parent->component<TransformComponent>():nullptr;
    auto snapshot=scene.make_game_object_snapshot(GameObjectSnapshotKind::Model,location.parent);
    snapshot.sibling_index=location.index; snapshot.name=scene.make_unique_game_object_name(name);
    snapshot.model=ModelComponentSnapshot{AssetHandle{uuid}};
    if(position) {
        glm::mat4 world(1); world[3]=glm::vec4(*position,1);
        if(parent) world=glm::inverse(transform->world_transform())*world;
        if(!snapshot.transform.set_from_matrix(world) || !finite_position(snapshot.transform.position)) return unavailable();
    }
    return create(scene,selection,stack,context,std::move(snapshot));
}
bool HierarchyController::can_place_model(const Scene& scene, const ModelDropLocation& location,
    std::optional<glm::vec3> position) const {
    if(position && !finite_position(*position)) return false;
    if(!location.parent.valid()) return true;
    const auto* parent=scene.game_object(location.parent);
    const auto* transform=parent?parent->component<TransformComponent>():nullptr;
    return transform && std::isfinite(glm::determinant(transform->world_transform())) &&
        std::abs(glm::determinant(transform->world_transform()))>1e-7f;
}
EditorCommandResult HierarchyController::place_model_prefab(
    Scene& scene, EditorCommandStack& stack, EditorCommandContext& context,
    const std::string& uuid, const std::string& name, const ModelDropLocation& location,
    std::optional<glm::vec3> position, uint64_t artifact_generation) {
    if (!allowed(stack, context) || !can_place_model(scene, location, position) ||
        scene.is_generated_model_prefab_member(location.parent)) return unavailable();
    auto& assets = scene.asset_manager();
    if (assets.project_context().runtime_read_only ||
        assets.project_context().project_uuid != context.command_scope().project_uuid) return unavailable();
    const auto& registry = assets.persistent_artifact_registry();
    const auto* row = registry.find(uuid);
    if (artifact_generation != assets.artifact_registry_generation() ||
        !row || row->state != sentwin::assets::ArtifactLifecycleState::Valid || row->model_prefab.uuid.empty())
        return EditorCommandResult::failed("Generated Model Prefab or drag generation is unavailable");
    const auto* parent = location.parent.valid() ? scene.game_object(location.parent) : nullptr;
    Transform placement;
    if (position) {
        glm::mat4 world(1.0f);
        world[3] = glm::vec4(*position, 1.0f);
        if (parent) world = glm::inverse(parent->component<TransformComponent>()->world_transform()) * world;
        if (!sentwin::assets::model_prefab_local_transform(world, placement.position, placement.rotation, placement.scale))
            return EditorCommandResult::failed("Model Prefab placement cannot be represented under this parent");
    }
    sentwin::assets::ModelContainerIndex index;
    sentwin::scene::PrefabData prefab;
    std::string error;
    if (!registry.read_model_prefab(row->model_prefab.uuid, assets.project_context().artifact_root(), index, &error) ||
        !sentwin::assets::prepare_model_prefab_template(index, row->model_generation,
            scene.make_unique_game_object_name(name), prefab, &error))
        return EditorCommandResult::failed(error);
    auto instance = sentwin::scene::PrefabInstantiationService::prepare(
        prefab, location.parent, location.index, placement, &error);
    if (!instance) return EditorCommandResult::failed(error);
    return stack.execute(std::make_unique<InstantiatePrefabCommand>(
        context.command_scope(), std::move(*instance)), context);
}
EditorCommandResult HierarchyController::edit_name(Scene& scene, EditorCommandStack& stack, EditorEditSession& session,
    EditorCommandContext& context, const GameObjectId& id, const std::string& before_frame,
    const std::string& candidate, HierarchyNameEditEvent event) {
    const bool owns = owns_name_edit(session);
    // Merely displaying a name is not an attempted command, even while the
    // lifecycle deliberately has no editable Scope. Active edits still validate.
    if (!event.any() && !(owns && name_target_ == id)) return EditorCommandResult::no_change();
    const auto current = context.command_scope();
    const auto expected = stack.current_command_scope();
    const auto edit_scope = owns ? EditorCommandScope{session.descriptor().project_uuid,
        session.descriptor().scene_id, session.descriptor().scene_generation} : EditorCommandScope{};
    const auto reject = [&](EditorCommandStatus status, const char* reason) {
        const auto describe = [](const EditorCommandScope& scope) {
            return "{project=" + scope.project_uuid + ", scene=" + scope.scene_identity +
                ", generation=" + std::to_string(scope.scene_generation) + "}";
        };
        auto result = EditorCommandResult::failed(std::string(reason) +
            "; target=" + id.value() + "; current=" + describe(current) +
            "; expected=" + describe(expected) + "; edit=" + describe(edit_scope) +
            "; accepting_commands=" + (stack.accepting_commands() ? "true" : "false"), status);
        result.attach_context("Rename GameObject", current, id.value());
        if (owns) {
            auto cancellation = context;
            // A stale caller may still supply the old Context after the stack
            // has switched. Never undo an old preview through a new resolver.
            if (edit_scope != current || edit_scope != expected || !current.valid()) {
                cancellation.project_id.clear();
                cancellation.scene_id.clear();
                cancellation.scene_generation = 0;
            }
            session.cancel_edit(cancellation);
        }
        clear_name_edit();
        return result;
    };
    if (current.project_uuid.empty() || expected.project_uuid.empty() ||
        current.project_uuid != expected.project_uuid)
        return reject(EditorCommandStatus::ProjectMismatch, "Rename Project Scope is invalid or mismatched");
    if (!current.valid() || !expected.valid() || current != expected)
        return reject(EditorCommandStatus::SceneMismatch, "Rename Scene identity or generation is invalid or mismatched");
    if (owns && edit_scope != current)
        return reject(edit_scope.project_uuid != current.project_uuid ? EditorCommandStatus::ProjectMismatch :
            EditorCommandStatus::SceneMismatch, "Rename transaction belongs to an earlier Scope");
    if (!stack.accepting_commands())
        return reject(EditorCommandStatus::Cancelled, "Rename commands are disabled by the editor lifecycle");
    if (stack.dangerous_operations_blocked())
        return reject(EditorCommandStatus::InternalError, "Rename command history is blocked after a dangerous failure");
    const auto* object=scene.game_object(id);
    if (!object) return reject(EditorCommandStatus::TargetMissing, "Rename target no longer exists");
    if (owns && name_target_ != id)
        return reject(EditorCommandStatus::Cancelled, "Rename event targets a different object than the active transaction");
    if(event.activated) {
        auto result=session.begin_edit({.project_uuid=context.project_id,.scene_id=context.scene_id,
            .scene_generation=context.scene_generation,.game_object_id=id,.component_type=ComponentType::Unknown,
            .merge_key="game-object-name:"+id.value(),.source=EditorEditSource::Inspector,.before_value=before_frame},
            std::make_unique<RenameGameObjectCommand>(context.scene_id,id,before_frame,before_frame),context);
        if(!result.success) return result;
        name_target_=id; name_before_=before_frame; name_changed_=false;
    }
    if(!owns_name_edit(session)) return EditorCommandResult::no_change();
    if(event.escape) {auto result=session.cancel_edit(context);clear_name_edit();return result;}
    if(event.changed && !candidate.empty()) {
        auto result=session.preview_update(candidate,std::make_unique<RenameGameObjectCommand>(context.scene_id,id,name_before_,candidate),context);
        if(!result.success) {session.cancel_edit(context);clear_name_edit();return result;} name_changed_=true;
    }
    if(!event.deactivated && !event.enter) return EditorCommandResult::no_change();
    const bool changed=!candidate.empty() && name_changed_ && !object->name().empty() && object->name()!=name_before_;
    auto result=changed?session.commit(stack,context):session.cancel(context);
    if (!result.success && session.active()) session.cancel_edit(context);
    clear_name_edit();return result;
}
} // namespace sentwin::editor
