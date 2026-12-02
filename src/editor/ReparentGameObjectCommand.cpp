#include "ReparentGameObjectCommand.h"

#include <chrono>
#include <utility>

namespace sentwin::editor {

ReparentGameObjectCommand::ReparentGameObjectCommand(
    std::string project_uuid, std::string scene_id,
    uint64_t scene_generation,
    sentwin::scene::GameObjectReparentRequest request,
    EditorCommandClock::time_point timestamp)
    : project_uuid_(std::move(project_uuid)),
      scene_generation_(scene_generation), request_(std::move(request)) {
    metadata_.name = "Reparent GameObject";
    metadata_.target_scene_id = std::move(scene_id);
    metadata_.timestamp = timestamp;
}

EditorCommandResult ReparentGameObjectCommand::execute(
    EditorCommandContext& context) {
    const auto started = EditorCommandClock::now();
    if (auto scope = validate_scope(context); !scope.success) return scope;
    auto* target = resolver(context);
    if (target == nullptr)
        return EditorCommandResult::failed("Reparent Scene resolver is unavailable");
    if (before_location_)
        return EditorCommandResult::failed(
            "Reparent command was already executed",
            EditorCommandError::InvalidSnapshot);
    if (!request_.object_id.valid() ||
        !target->query_reparent_location(request_.object_id))
        return EditorCommandResult::failed(
            "Reparent target no longer exists",
            EditorCommandError::TargetMissing);
    if (request_.target_parent_id.valid() &&
        !target->query_reparent_location(request_.target_parent_id))
        return EditorCommandResult::failed(
            "Reparent target Parent no longer exists",
            EditorCommandError::TargetMissing);

    auto plan = target->can_reparent_game_object(request_);
    if (!plan)
        return EditorCommandResult::failed(
            "Reparent request is invalid", EditorCommandError::InvalidProperty);
    if (plan->kind == sentwin::scene::GameObjectReparentKind::NoChange)
        return EditorCommandResult::failed(
            "Reparent request has no effect", EditorCommandError::Cancelled);

    before_location_ = plan->source;
    after_location_ = plan->target;
    auto before = target->query_reparent_transform(request_.object_id);
    if (!before) {
        before_location_.reset();
        after_location_.reset();
        return EditorCommandResult::failed(
            "Reparent target no longer exists", EditorCommandError::TargetMissing);
    }
    before_local_ = before->local;
    before_world_ = before->world;
    before_local_generation_ = before->local_generation;
    before_world_generation_ = before->world_generation;

    request_.target_parent_id = plan->target.parent_id;
    request_.target_sibling_index = plan->target.sibling_index;
    auto result = target->reparent_game_object_for_command(request_);
    if (!result.success) {
        before_location_.reset();
        after_location_.reset();
        before_local_.reset();
        return result;
    }
    auto after = target->query_reparent_transform(request_.object_id);
    if (!after) {
        const auto rollback = target->restore_reparent_state_for_command(
            request_.object_id, *before_location_, before_local_);
        before_location_.reset();
        after_location_.reset();
        before_local_.reset();
        return EditorCommandResult::failed(
            rollback.success
                ? "Reparent result is unavailable; operation was rolled back"
                : "Reparent result is unavailable and rollback failed",
            EditorCommandError::InternalError);
    }
    after_local_ = after->local;
    after_world_ = after->world;
    after_local_generation_ = after->local_generation;
    after_world_generation_ = after->world_generation;
    target->trace_reparent_command(
        "Execute", request_.object_id, *before_location_, *after_location_,
        request_.keep_world_transform,
        std::chrono::duration<double, std::milli>(
            EditorCommandClock::now() - started).count());
    return EditorCommandResult::ok();
}

EditorCommandResult ReparentGameObjectCommand::undo(
    EditorCommandContext& context) {
    if (!before_location_)
        return EditorCommandResult::failed(
            "Reparent before state is unavailable",
            EditorCommandError::InvalidSnapshot);
    return restore(context, *before_location_, before_local_);
}

EditorCommandResult ReparentGameObjectCommand::redo(
    EditorCommandContext& context) {
    if (!after_location_)
        return EditorCommandResult::failed(
            "Reparent after state is unavailable",
            EditorCommandError::InvalidSnapshot);
    return restore(context, *after_location_, after_local_);
}

std::size_t ReparentGameObjectCommand::estimated_memory_bytes() const noexcept {
    return sizeof(*this) + project_uuid_.capacity() +
        metadata_.name.capacity() + metadata_.target_scene_id.capacity() +
        request_.object_id.value().capacity() +
        request_.target_parent_id.value().capacity();
}

EditorCommandResult ReparentGameObjectCommand::validate_scope(
    const EditorCommandContext& context) const {
    return validate_command_scope(
        {project_uuid_, metadata_.target_scene_id, scene_generation_},
        context.command_scope());
}

IReparentGameObjectCommandTargetResolver*
ReparentGameObjectCommand::resolver(EditorCommandContext& context) const {
    return dynamic_cast<IReparentGameObjectCommandTargetResolver*>(
        context.target_resolver);
}

EditorCommandResult ReparentGameObjectCommand::restore(
    EditorCommandContext& context,
    const sentwin::scene::GameObjectHierarchyLocation& location,
    const std::optional<Transform>& local_transform) {
    if (auto scope = validate_scope(context); !scope.success) return scope;
    auto* target = resolver(context);
    if (target == nullptr)
        return EditorCommandResult::failed("Reparent Scene resolver is unavailable");
    if (!target->query_reparent_location(request_.object_id))
        return EditorCommandResult::failed(
            "Reparent target no longer exists",
            EditorCommandError::TargetMissing);
    if (location.parent_id.valid() &&
        !target->query_reparent_location(location.parent_id))
        return EditorCommandResult::failed(
            "Reparent Parent no longer exists; hierarchy was not changed",
            EditorCommandError::TargetMissing);
    const auto started = EditorCommandClock::now();
    auto result = target->restore_reparent_state_for_command(
        request_.object_id, location, local_transform);
    if (result.success) {
        const bool undoing = before_location_ && location == *before_location_;
        target->trace_reparent_command(
            undoing ? "Undo" : "Redo", request_.object_id,
            *before_location_, *after_location_, request_.keep_world_transform,
            std::chrono::duration<double, std::milli>(
                EditorCommandClock::now() - started).count());
    }
    return result;
}

} // namespace sentwin::editor
