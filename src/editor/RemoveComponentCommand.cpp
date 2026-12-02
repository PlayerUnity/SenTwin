#include "RemoveComponentCommand.h"

#include <utility>

namespace sentwin::editor {

RemoveComponentCommand::RemoveComponentCommand(
    std::string project_uuid,
    std::string scene_identity,
    std::uint64_t scene_generation,
    GameObjectId object_id,
    ComponentType component_type,
    EditorCommandClock::time_point timestamp)
    : project_uuid_(std::move(project_uuid)),
      scene_generation_(scene_generation),
      object_id_(std::move(object_id)),
      component_type_(component_type) {
    metadata_.name = "Remove Component";
    metadata_.target_scene_id = std::move(scene_identity);
    metadata_.timestamp = timestamp;
}

EditorCommandResult RemoveComponentCommand::execute(
    EditorCommandContext& context) {
    if (auto scope = validate_scope(context); !scope.success) return scope;
    if (snapshot_)
        return EditorCommandResult::failed(
            "Remove Component command was already executed",
            EditorCommandStatus::InvalidSnapshot);
    auto* target = resolver(context);
    if (!target)
        return EditorCommandResult::failed(
            "Remove Component resolver is unavailable",
            EditorCommandStatus::InternalError);

    sentwin::scene::ComponentSnapshot captured = sentwin::scene::CameraSnapshot{};
    auto capture = target->capture_component_for_command(
        object_id_, component_type_, captured);
    if (!capture.success || capture.no_change_result() ||
        capture.status() == EditorCommandStatus::Cancelled)
        return capture;
    if (sentwin::scene::component_type(captured) != component_type_)
        return EditorCommandResult::failed(
            "Captured component snapshot type does not match the target",
            EditorCommandStatus::InvalidSnapshot);
    if (auto validation = sentwin::scene::validate_component_snapshot(captured);
        !validation.success)
        return EditorCommandResult::failed(
            std::move(validation.error), EditorCommandStatus::InvalidSnapshot);

    auto removed = target->remove_component_for_command(
        object_id_, component_type_);
    if (!removed.success || removed.no_change_result() ||
        removed.status() == EditorCommandStatus::Cancelled)
        return removed;
    snapshot_ = std::move(captured);
    return removed;
}

EditorCommandResult RemoveComponentCommand::undo(
    EditorCommandContext& context) {
    if (auto scope = validate_scope(context); !scope.success) return scope;
    if (!snapshot_)
        return EditorCommandResult::failed(
            "Remove Component snapshot is unavailable",
            EditorCommandStatus::InvalidSnapshot);
    if (auto validation = sentwin::scene::validate_component_snapshot(*snapshot_);
        !validation.success)
        return EditorCommandResult::failed(
            std::move(validation.error), EditorCommandStatus::InvalidSnapshot);
    auto* target = resolver(context);
    if (!target)
        return EditorCommandResult::failed(
            "Remove Component resolver is unavailable",
            EditorCommandStatus::InternalError);
    return target->restore_component_for_command(object_id_, *snapshot_);
}

EditorCommandResult RemoveComponentCommand::redo(
    EditorCommandContext& context) {
    if (auto scope = validate_scope(context); !scope.success) return scope;
    if (!snapshot_)
        return EditorCommandResult::failed(
            "Remove Component snapshot is unavailable",
            EditorCommandStatus::InvalidSnapshot);
    if (auto validation = sentwin::scene::validate_component_snapshot(*snapshot_);
        !validation.success)
        return EditorCommandResult::failed(
            std::move(validation.error), EditorCommandStatus::InvalidSnapshot);
    auto* target = resolver(context);
    if (!target)
        return EditorCommandResult::failed(
            "Remove Component resolver is unavailable",
            EditorCommandStatus::InternalError);
    return target->remove_component_for_command(object_id_, component_type_);
}

std::size_t RemoveComponentCommand::estimated_memory_bytes() const noexcept {
    std::size_t bytes = sizeof(*this) + project_uuid_.capacity() +
        metadata_.name.capacity() + metadata_.target_scene_id.capacity() +
        metadata_.merge_key.capacity() + object_id_.value().capacity();
    if (snapshot_)
        bytes += sentwin::scene::estimate_memory_bytes(*snapshot_);
    return bytes;
}

EditorCommandResult RemoveComponentCommand::validate_scope(
    const EditorCommandContext& context) const {
    if (auto result = validate_command_scope(
            {project_uuid_, metadata_.target_scene_id, scene_generation_},
            context.command_scope()); !result.success)
        return result;
    if (!object_id_.valid())
        return EditorCommandResult::failed(
            "Remove Component target GameObjectId is invalid",
            EditorCommandStatus::TargetMissing);
    return EditorCommandResult::ok();
}

IRemoveComponentCommandTargetResolver* RemoveComponentCommand::resolver(
    EditorCommandContext& context) const {
    return dynamic_cast<IRemoveComponentCommandTargetResolver*>(
        context.target_resolver);
}

} // namespace sentwin::editor
