#include "AddComponentCommand.h"

#include <utility>

namespace sentwin::editor {

AddComponentCommand::AddComponentCommand(
    std::string project_uuid,
    std::string scene_identity,
    std::uint64_t scene_generation,
    GameObjectId object_id,
    ComponentType component_type,
    std::optional<sentwin::scene::ComponentSnapshot> initial_snapshot,
    EditorCommandClock::time_point timestamp)
    : project_uuid_(std::move(project_uuid)),
      scene_generation_(scene_generation),
      object_id_(std::move(object_id)),
      component_type_(component_type),
      initial_snapshot_(std::move(initial_snapshot)) {
    metadata_.name = "Add Component";
    metadata_.target_scene_id = std::move(scene_identity);
    metadata_.timestamp = timestamp;
}

EditorCommandResult AddComponentCommand::execute(
    EditorCommandContext& context) {
    if (auto scope = validate_scope(context); !scope.success) return scope;
    if (snapshot_)
        return EditorCommandResult::failed(
            "Add Component command was already executed",
            EditorCommandStatus::InvalidSnapshot);
    auto* target = resolver(context);
    if (!target)
        return EditorCommandResult::failed(
            "Add Component resolver is unavailable",
            EditorCommandStatus::InternalError);
    if (initial_snapshot_) {
        const auto validation =
            sentwin::scene::validate_component_snapshot(*initial_snapshot_);
        if (!validation.success ||
            sentwin::scene::component_type(*initial_snapshot_) != component_type_)
            return EditorCommandResult::failed(
                validation.success ? "Initial component snapshot type mismatched"
                                   : validation.error,
                EditorCommandStatus::InvalidSnapshot);
        auto result = target->restore_component_for_command(
            object_id_, *initial_snapshot_);
        if (result.success && !result.no_change_result())
            snapshot_ = *initial_snapshot_;
        return result;
    }
    sentwin::scene::ComponentSnapshot created = sentwin::scene::CameraSnapshot{};
    auto result = target->add_component_for_command(
        object_id_, component_type_, created);
    if (!result.success || result.no_change_result() ||
        result.status() == EditorCommandStatus::Cancelled)
        return result;
    if (auto validation = sentwin::scene::validate_component_snapshot(created);
        !validation.success) {
        const auto rollback = target->remove_component_for_command(
            object_id_, component_type_);
        return EditorCommandResult::failed(
            rollback.success
                ? "Added component produced an invalid snapshot; addition was rolled back"
                : "Added component produced an invalid snapshot and rollback failed",
            EditorCommandStatus::InvalidSnapshot);
    }
    if (sentwin::scene::component_type(created) != component_type_) {
        const auto rollback = target->remove_component_for_command(
            object_id_, component_type_);
        return EditorCommandResult::failed(
            rollback.success
                ? "Added component snapshot type mismatched; addition was rolled back"
                : "Added component snapshot type mismatched and rollback failed",
            EditorCommandStatus::InvalidSnapshot);
    }
    snapshot_ = std::move(created);
    return result;
}
 
EditorCommandResult AddComponentCommand::undo(
    EditorCommandContext& context) {
    if (auto scope = validate_scope(context); !scope.success) return scope;
    if (!snapshot_)
        return EditorCommandResult::failed(
            "Add Component snapshot is unavailable",
            EditorCommandStatus::InvalidSnapshot);
    auto* target = resolver(context);
    if (!target)
        return EditorCommandResult::failed(
            "Add Component resolver is unavailable",
            EditorCommandStatus::InternalError);
    return target->remove_component_for_command(object_id_, component_type_);
}

EditorCommandResult AddComponentCommand::redo(
    EditorCommandContext& context) {
    if (auto scope = validate_scope(context); !scope.success) return scope;
    if (!snapshot_)
        return EditorCommandResult::failed(
            "Add Component snapshot is unavailable",
            EditorCommandStatus::InvalidSnapshot);
    if (auto validation = sentwin::scene::validate_component_snapshot(*snapshot_);
        !validation.success)
        return EditorCommandResult::failed(
            std::move(validation.error), EditorCommandStatus::InvalidSnapshot);
    auto* target = resolver(context);
    if (!target)
        return EditorCommandResult::failed(
            "Add Component resolver is unavailable",
            EditorCommandStatus::InternalError);
    return target->restore_component_for_command(object_id_, *snapshot_);
}

std::size_t AddComponentCommand::estimated_memory_bytes() const noexcept {
    std::size_t bytes = sizeof(*this) + project_uuid_.capacity() +
        metadata_.name.capacity() + metadata_.target_scene_id.capacity() +
        metadata_.merge_key.capacity() + object_id_.value().capacity();
    if (snapshot_)
        bytes += sentwin::scene::estimate_memory_bytes(*snapshot_);
    return bytes;
}

EditorCommandResult AddComponentCommand::validate_scope(
    const EditorCommandContext& context) const {
    if (auto result = validate_command_scope(
            {project_uuid_, metadata_.target_scene_id, scene_generation_},
            context.command_scope()); !result.success)
        return result;
    if (!object_id_.valid())
        return EditorCommandResult::failed(
            "Add Component target GameObjectId is invalid",
            EditorCommandStatus::TargetMissing);
    return EditorCommandResult::ok();
}

IAddComponentCommandTargetResolver* AddComponentCommand::resolver(
    EditorCommandContext& context) const {
    return dynamic_cast<IAddComponentCommandTargetResolver*>(
        context.target_resolver);
}

} // namespace sentwin::editor
