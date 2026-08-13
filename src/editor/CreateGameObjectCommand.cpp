#include "CreateGameObjectCommand.h"

#include <utility>

namespace nexus::editor {

CreateGameObjectCommand::CreateGameObjectCommand(
    std::string scene_id,
    GameObjectSnapshot snapshot,
    GameObjectId previous_selection,
    EditorCommandClock::time_point timestamp)
    : snapshot_(std::move(snapshot)),
      previous_selection_(std::move(previous_selection)) {
    metadata_.name = "Create " + snapshot_.name;
    metadata_.target_scene_id = std::move(scene_id);
    metadata_.timestamp = timestamp;
}

EditorCommandResult CreateGameObjectCommand::execute(
    EditorCommandContext& context) {
    auto* target = resolver(context);
    if (target == nullptr)
        return EditorCommandResult::failed(
            "Create GameObject command resolver is unavailable");
    if (!snapshot_.id.valid())
        return EditorCommandResult::failed(
            "Create GameObject snapshot has an invalid ID");
    if (target->game_object_exists(snapshot_.id))
        return EditorCommandResult::failed(
            "Create GameObject target ID already exists");
    auto result = target->restore_game_object(snapshot_);
    if (result.success)
        target->select_game_object_after_command(snapshot_.id);
    return result;
}

EditorCommandResult CreateGameObjectCommand::undo(
    EditorCommandContext& context) {
    auto* target = resolver(context);
    if (target == nullptr)
        return EditorCommandResult::failed(
            "Create GameObject command resolver is unavailable");
    GameObjectSnapshot removed;
    auto result = target->remove_created_game_object(snapshot_.id, removed);
    if (!result.success) return result;
    // Preserve children/components added after creation so Undo removes the
    // complete subtree and Redo restores the exact stable identities.
    snapshot_ = std::move(removed);
    target->select_game_object_after_command(
        target->game_object_exists(previous_selection_)
            ? previous_selection_
            : GameObjectId{});
    return EditorCommandResult::ok();
}

EditorCommandResult CreateGameObjectCommand::redo(
    EditorCommandContext& context) {
    return execute(context);
}

ICreateGameObjectCommandTargetResolver*
CreateGameObjectCommand::resolver(EditorCommandContext& context) const {
    return dynamic_cast<ICreateGameObjectCommandTargetResolver*>(
        context.target_resolver);
}

} // namespace nexus::editor
