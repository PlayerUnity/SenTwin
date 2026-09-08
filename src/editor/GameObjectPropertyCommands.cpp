#include "GameObjectPropertyCommands.h"

#include <utility>

namespace nexus::editor {
namespace {

IGameObjectPropertyCommandTargetResolver* resolver(
    EditorCommandContext& context) {
    return dynamic_cast<IGameObjectPropertyCommandTargetResolver*>(
        context.target_resolver);
}

} // namespace

RenameGameObjectCommand::RenameGameObjectCommand(
    std::string scene_id,
    GameObjectId game_object_id,
    std::string before,
    std::string after,
    EditorCommandClock::time_point timestamp)
    : game_object_id_(std::move(game_object_id)),
      before_(std::move(before)),
      after_(std::move(after)) {
    metadata_.name = "Rename GameObject";
    metadata_.target_scene_id = std::move(scene_id);
    metadata_.merge_key = "game-object-name:" + game_object_id_.value();
    metadata_.timestamp = timestamp;
}

EditorCommandResult RenameGameObjectCommand::execute(
    EditorCommandContext& context) {
    if (before_ == after_) return EditorCommandResult::ok();
    return apply(context, after_);
}

EditorCommandResult RenameGameObjectCommand::undo(
    EditorCommandContext& context) {
    return apply(context, before_);
}

EditorCommandResult RenameGameObjectCommand::redo(
    EditorCommandContext& context) {
    return apply(context, after_);
}

bool RenameGameObjectCommand::try_merge(const IEditorCommand& newer) {
    const auto* rename = dynamic_cast<const RenameGameObjectCommand*>(&newer);
    if (rename == nullptr || rename->game_object_id_ != game_object_id_ ||
        rename->metadata_.target_scene_id != metadata_.target_scene_id)
        return false;
    after_ = rename->after_;
    metadata_.timestamp = rename->metadata_.timestamp;
    return true;
}

EditorCommandResult RenameGameObjectCommand::apply(
    EditorCommandContext& context,
    const std::string& name) const {
    if (!game_object_id_.valid())
        return EditorCommandResult::failed(
            "Rename target GameObjectId is invalid",
            EditorCommandError::TargetMissing);
    if (name.empty())
        return EditorCommandResult::failed("GameObject name cannot be empty");
    auto* target = resolver(context);
    if (target == nullptr)
        return EditorCommandResult::failed(
            "GameObject property command resolver is unavailable");
    return target->rename_game_object(game_object_id_, name);
}

SetGameObjectActiveCommand::SetGameObjectActiveCommand(
    std::string scene_id,
    GameObjectId game_object_id,
    bool before,
    bool after,
    EditorCommandClock::time_point timestamp)
    : game_object_id_(std::move(game_object_id)),
      before_(before),
      after_(after) {
    metadata_.name = after_ ? "Activate GameObject" : "Deactivate GameObject";
    metadata_.target_scene_id = std::move(scene_id);
    // Checkbox toggles are discrete user actions. Unlike text input they must
    // remain independently undoable even when clicked within the merge window.
    metadata_.merge_key.clear();
    metadata_.timestamp = timestamp;
}

EditorCommandResult SetGameObjectActiveCommand::execute(
    EditorCommandContext& context) {
    if (before_ == after_) return EditorCommandResult::ok();
    return apply(context, after_);
}

EditorCommandResult SetGameObjectActiveCommand::undo(
    EditorCommandContext& context) {
    return apply(context, before_);
}

EditorCommandResult SetGameObjectActiveCommand::redo(
    EditorCommandContext& context) {
    return apply(context, after_);
}

bool SetGameObjectActiveCommand::try_merge(const IEditorCommand& newer) {
    (void)newer;
    return false;
}

EditorCommandResult SetGameObjectActiveCommand::apply(
    EditorCommandContext& context,
    bool active) const {
    if (!game_object_id_.valid())
        return EditorCommandResult::failed(
            "Active target GameObjectId is invalid",
            EditorCommandError::TargetMissing);
    auto* target = resolver(context);
    if (target == nullptr)
        return EditorCommandResult::failed(
            "GameObject property command resolver is unavailable");
    return target->set_game_object_active(game_object_id_, active);
}

} // namespace nexus::editor
