#include "InspectorEditController.h"
#include "InspectorPropertyEditCoordinator.h"
#include "TransformCommand.h"
#include "../scene/Scene.h"
#include "../scene/TransformComponent.h"
#include <cmath>

namespace sentwin::editor {
namespace {
bool matches(const EditorEditDescriptor& d, const EditorCommandContext& c) {
    return d.project_uuid == c.project_id && d.scene_id == c.scene_id && d.scene_generation == c.scene_generation;
}
std::string control_key(const InspectorTransformTarget& target, EditorEditSource source, TransformCommandOperation op, int axis) {
    return "transform:" + target.object.value() + ":" + std::to_string(static_cast<int>(source)) + ":" +
        std::to_string(static_cast<int>(op)) + ":" + std::to_string(axis);
}
bool allowed(const EditorCommandStack& stack, const EditorCommandContext& context, const InspectorTransformTarget& target) {
    return target.scope.valid() && target.scope == context.command_scope() &&
        stack.current_command_scope() == context.command_scope() && stack.accepting_commands();
}
EditorCommandResult unavailable() { return EditorCommandResult::failed("Transform target, property or Scope is unavailable", EditorCommandError::TargetMissing); }
}
bool InspectorEditController::transform_session(const EditorEditSession& session) {
    return session.active() && session.descriptor().component_type == ComponentType::Transform &&
        session.descriptor().transform_operation && std::any_cast<Transform>(&session.descriptor().before_value) &&
        (session.descriptor().source == EditorEditSource::Inspector || session.descriptor().source == EditorEditSource::Gizmo);
}
EditorCommandResult InspectorEditController::validate_target(const Scene* scene,
    EditorEditSession& session, EditorCommandContext& context) {
    if (!session.active()) return EditorCommandResult::no_change();
    const auto& descriptor = session.descriptor();
    const auto* object = scene ? scene->game_object(descriptor.game_object_id) : nullptr;
    if (!matches(descriptor, context) || !object ||
        (descriptor.component_type != ComponentType::Unknown && !object->has_component(descriptor.component_type)))
        return session.cancel_edit(context);
    return EditorCommandResult::no_change();
}
std::optional<Transform> InspectorEditController::read_local(const Scene& scene,
    const InspectorTransformTarget& target, const EditorCommandScope& scope) {
    if (!scope.valid() || target.scope != scope) return {};
    const auto* object = scene.game_object(target.object);
    const auto* component = object ? object->component<TransformComponent>() : nullptr;
    return component ? std::optional<Transform>{component->local_transform()} : std::nullopt;
}
bool InspectorEditController::owns(const EditorEditSession& session, const EditorCommandContext& context,
    const InspectorTransformTarget& target, EditorEditSource source, TransformCommandOperation op, int axis) {
    return transform_session(session) && target.scope == context.command_scope() && matches(session.descriptor(),context) &&
        session.descriptor().game_object_id == target.object && session.descriptor().source == source &&
        session.descriptor().transform_operation == op && session.descriptor().merge_key == control_key(target,source,op,axis);
}
InspectorEditResult InspectorEditController::finish_active(const Scene* scene, EditorCommandStack& stack,
    EditorEditSession& session, EditorCommandContext& context) {
    if (!transform_session(session)) {
        const auto result = InspectorPropertyEditCoordinator::finish_before_begin(stack,session,context);
        return {result.command,result.cancelled_ui_drag};
    }
    const auto& d = session.descriptor();
    if (!scene || !matches(d,context)) return {session.cancel_edit(context)};
    const auto current = read_local(*scene,{context.command_scope(),d.game_object_id},context.command_scope());
    const auto* before = std::any_cast<Transform>(&d.before_value);
    const bool changed = current && before && session.changed() && !equal_transform_snapshot(*before,*current);
    return {changed ? session.commit_edit(stack,context) : session.cancel_edit(context)};
}
InspectorEditResult InspectorEditController::begin(const Scene& scene, EditorCommandStack& stack,
    EditorEditSession& session, EditorCommandContext& context, const InspectorTransformTarget& target,
    EditorEditSource source, TransformCommandOperation op, int axis) {
    if (!allowed(stack,context,target) || axis < 0 || axis > 2 ||
        (op != TransformCommandOperation::Position && op != TransformCommandOperation::Rotation && op != TransformCommandOperation::Scale) ||
        (source != EditorEditSource::Inspector && source != EditorEditSource::Gizmo)) return {unavailable()};
    if (!read_local(scene,target,context.command_scope())) return {unavailable()};
    auto result = finish_active(&scene,stack,session,context);
    if (!result.command.success) return result;
    const auto before = read_local(scene,target,context.command_scope());
    if (!before) { result.command = unavailable(); return result; }
    result.command = session.begin_edit({.project_uuid=context.project_id,.scene_id=context.scene_id,
        .scene_generation=context.scene_generation,.game_object_id=target.object,.component_type=ComponentType::Transform,
        .transform_operation=op,.merge_key=control_key(target,source,op,axis),.source=source,.before_value=*before},
        std::make_unique<TransformCommand>(context.scene_id,target.object,*before,*before,op),context);
    return result;
}
EditorCommandResult InspectorEditController::preview(const Scene& scene, EditorEditSession& session,
    EditorCommandContext& context, const InspectorTransformTarget& target, EditorEditSource source,
    TransformCommandOperation op, int axis, const Transform& candidate) {
    if (!owns(session,context,target,source,op,axis)) return unavailable();
    if (!read_local(scene,target,context.command_scope()) || !valid_transform_snapshot(candidate)) {
        session.cancel_edit(context); return unavailable();
    }
    const auto before = *std::any_cast<Transform>(&session.descriptor().before_value);
    const auto result = session.preview_update(candidate,
        std::make_unique<TransformCommand>(context.scene_id,target.object,before,candidate,op),context);
    if (!result.success && session.active()) session.cancel_edit(context);
    return result;
}
InspectorEditResult InspectorEditController::apply(const Scene& scene, EditorCommandStack& stack,
    EditorEditSession& session, EditorCommandContext& context, const InspectorTransformEdit& edit, bool editable) {
    const auto& e = edit.event;
    if (!e.activated && !e.deactivated && !e.enter && !e.escape && !e.changed) return {};
    if (!editable || !allowed(stack,context,edit.target)) return {unavailable()};
    InspectorEditResult result;
    if (e.activated) {
        result = begin(scene,stack,session,context,edit.target,EditorEditSource::Inspector,edit.operation,edit.axis);
        if (!result.command.success) return result;
    }
    if (!owns(session,context,edit.target,EditorEditSource::Inspector,edit.operation,edit.axis)) return result;
    if (e.escape) { result.command = session.cancel_edit(context); return result; }
    if (e.changed) {
        result.command = preview(scene,session,context,edit.target,EditorEditSource::Inspector,edit.operation,edit.axis,edit.candidate);
        if (!result.command.success) return result;
    }
    if (e.deactivated || e.enter) {
        const auto finished = finish_active(&scene,stack,session,context);
        result.command = finished.command; result.cancelled_ui_drag |= finished.cancelled_ui_drag;
    }
    return result;
}
EditorCommandResult InspectorEditController::preview_world(const Scene& scene, EditorEditSession& session,
    EditorCommandContext& context, const InspectorTransformTarget& target, const glm::mat4& world) {
    if (!transform_session(session) || session.descriptor().source != EditorEditSource::Gizmo) return unavailable();
    const auto op = *session.descriptor().transform_operation;
    if (!owns(session,context,target,EditorEditSource::Gizmo,op)) return unavailable();
    const auto* object = scene.game_object(target.object);
    auto local = read_local(scene,target,context.command_scope());
    if (!object || !local) { session.cancel_edit(context); return unavailable(); }
    glm::mat4 parent_world(1.f);
    if (const auto* parent = scene.game_object(object->parent_id()))
        if (const auto* transform = parent->component<TransformComponent>()) parent_world = transform->world_transform();
    // Same inverse(parent) * manipulated-world and original TRS decomposition.
    const auto determinant = glm::determinant(parent_world);
    if (!std::isfinite(determinant) || determinant == 0.f || !local->set_from_matrix(glm::inverse(parent_world)*world)) {
        session.cancel_edit(context); return unavailable();
    }
    return preview(scene,session,context,target,EditorEditSource::Gizmo,op,0,*local);
}
EditorCommandResult InspectorEditController::reset(const Scene& scene, EditorCommandStack& stack,
    EditorEditSession& session, EditorCommandContext& context, const InspectorTransformTarget& target, bool editable) {
    if (!editable || !allowed(stack,context,target)) return unavailable();
    if (!read_local(scene,target,context.command_scope())) return unavailable();
    // Reset cancels the uncommitted preview first: Undo restores the authored
    // Before, never an intermediate preview that had no history of its own.
    if (session.active()) { const auto cancelled=session.cancel_edit(context); if(!cancelled.success)return cancelled; }
    const auto before = read_local(scene,target,context.command_scope());
    if (!before) return unavailable();
    if (equal_transform_snapshot(*before,Transform{})) return EditorCommandResult::no_change();
    return stack.execute(std::make_unique<TransformCommand>(context.scene_id,target.object,*before,Transform{},TransformCommandOperation::Reset),context);
}
EditorCommandResult InspectorEditController::reconcile(const Scene* scene, EditorCommandStack& stack,
    EditorEditSession& session, EditorCommandContext& context, const GameObjectId& selected,
    bool editable, bool source_read_only, bool escape, bool focus_lost, bool popup) {
    if (!transform_session(session)) return EditorCommandResult::no_change();
    const auto& d = session.descriptor();
    if (!scene || !matches(d,context) || !editable || escape ||
        !read_local(*scene,{context.command_scope(),d.game_object_id},context.command_scope()) ||
        (source_read_only && d.source==EditorEditSource::Gizmo)) return session.cancel_edit(context);
    if (selected!=d.game_object_id || source_read_only || focus_lost || popup)
        return finish_active(scene,stack,session,context).command;
    return EditorCommandResult::no_change();
}
}
