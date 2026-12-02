#include "CreateGameObjectCommand.h"

#include <unordered_set>
#include <utility>

namespace {
sentwin::editor::EditorCommandResult validate_create_snapshot(
    const GameObjectSnapshot& snapshot,
    const GameObjectId& expected_parent,
    const sentwin::editor::ICreateGameObjectCommandTargetResolver& target,
    std::unordered_set<GameObjectId>& ids) {
    using sentwin::editor::EditorCommandError;
    using sentwin::editor::EditorCommandResult;
    if (!snapshot.id.valid() || snapshot.name.empty() ||
        snapshot.parent_id != expected_parent || !ids.insert(snapshot.id).second)
        return EditorCommandResult::failed(
            "Create GameObject snapshot hierarchy is invalid",
            EditorCommandError::InvalidSnapshot);
    if (target.game_object_exists(snapshot.id))
        return EditorCommandResult::failed(
            "Create GameObject stable ID already exists",
            EditorCommandError::InvalidSnapshot);
    for (const auto& child : snapshot.children) {
        auto result = validate_create_snapshot(child, snapshot.id, target, ids);
        if (!result.success) return result;
    }
    return EditorCommandResult::ok();
}
}

namespace sentwin::editor {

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
    if (snapshot_.parent_id.valid() &&
        !target->game_object_exists(snapshot_.parent_id))
        return EditorCommandResult::failed(
            "Create GameObject Parent no longer exists",
            EditorCommandError::TargetMissing);
    std::unordered_set<GameObjectId> ids;
    if (auto validation = validate_create_snapshot(
            snapshot_, snapshot_.parent_id, *target, ids);
        !validation.success) return validation;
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

} // namespace sentwin::editor
