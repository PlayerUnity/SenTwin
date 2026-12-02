#include "DeleteGameObjectCommand.h"

#include <utility>

namespace {
std::size_t subtree_object_count(
    const sentwin::scene::GameObjectSubtreeNodeSnapshot& node) {
    std::size_t count = 1;
    for (const auto& child : node.children)
        count += subtree_object_count(child);
    return count;
}
}

namespace sentwin::editor {

DeleteGameObjectCommand::DeleteGameObjectCommand(
    std::string scene_id,
    GameObjectId target_id,
    EditorCommandClock::time_point timestamp)
    : target_id_(std::move(target_id)) {
    metadata_.name = "Delete GameObject";
    metadata_.target_scene_id = std::move(scene_id);
    metadata_.timestamp = timestamp;
}

EditorCommandResult DeleteGameObjectCommand::execute(
    EditorCommandContext& context) {
    return remove(context, true);
}

EditorCommandResult DeleteGameObjectCommand::undo(
    EditorCommandContext& context) {
    const auto started = EditorCommandClock::now();
    auto* target = resolver(context);
    if (target == nullptr)
        return EditorCommandResult::failed(
            "Delete GameObject Scene resolver is unavailable");
    if (!snapshot_ || !selection_)
        return EditorCommandResult::failed(
            "Delete GameObject snapshot or selection state is unavailable",
            EditorCommandError::InvalidSnapshot);
    auto validation = sentwin::scene::validate_snapshot_for_restore(
        *snapshot_, [&](const GameObjectId& id) {
            return target->scene_game_object_exists(id);
        });
    if (!validation.success)
        return EditorCommandResult::failed(
            std::move(validation.error), EditorCommandError::InvalidSnapshot);
    GameObjectId restore_parent = snapshot_->original_parent_id;
    const bool parent_degraded = restore_parent.valid() &&
        !target->scene_game_object_exists(restore_parent);
    if (parent_degraded) restore_parent = {};
    auto result = target->restore_delete_subtree(
        *snapshot_, restore_parent,
        snapshot_->original_sibling_index);
    if (result.success) {
        target->apply_delete_selection(*selection_, true);
        target->mark_delete_scene_modified();
        target->trace_delete_command(
            "Undo", target_id_,
            sentwin::scene::estimate_memory_bytes(*snapshot_),
            subtree_object_count(snapshot_->root),
            std::chrono::duration<double, std::milli>(
                EditorCommandClock::now() - started).count());
    }
    if (result.success && parent_degraded)
        return EditorCommandResult::ok(
            "Original Parent is missing; restored subtree at Scene Root");
    return result;
}

EditorCommandResult DeleteGameObjectCommand::redo(
    EditorCommandContext& context) {
    return remove(context, false);
}

std::size_t DeleteGameObjectCommand::estimated_memory_bytes() const noexcept {
    std::size_t bytes = sizeof(*this) + target_id_.value().capacity() +
        metadata_.name.capacity() + metadata_.target_scene_id.capacity() +
        metadata_.merge_key.capacity();
    if (snapshot_)
        bytes += sentwin::scene::estimate_memory_bytes(*snapshot_);
    if (selection_) {
        bytes += selection_->selected_ids.capacity() * sizeof(GameObjectId);
        for (const GameObjectId& id : selection_->selected_ids)
            bytes += id.value().capacity();
        bytes += selection_->primary_id.value().capacity();
        if (selection_->model_node_object_id)
            bytes += selection_->model_node_object_id->value().capacity();
    }
    return bytes;
}

IDeleteGameObjectCommandTargetResolver* DeleteGameObjectCommand::resolver(
    EditorCommandContext& context) const {
    return dynamic_cast<IDeleteGameObjectCommandTargetResolver*>(
        context.target_resolver);
}

EditorCommandResult DeleteGameObjectCommand::remove(
    EditorCommandContext& context,
    bool capture) {
    const auto started = EditorCommandClock::now();
    auto* target = resolver(context);
    if (target == nullptr)
        return EditorCommandResult::failed(
            "Delete GameObject Scene resolver is unavailable");
    if (!target_id_.valid())
        return EditorCommandResult::failed(
            "Delete GameObject target ID is invalid",
            EditorCommandError::InvalidSnapshot);
    if (!target->scene_game_object_exists(target_id_))
        return EditorCommandResult::failed(
            "Delete GameObject target no longer exists",
            EditorCommandError::TargetMissing);
    if (capture) {
        selection_ = target->capture_delete_selection();
        std::string error;
        snapshot_ = target->capture_delete_subtree(target_id_, &error);
        if (!snapshot_)
            return EditorCommandResult::failed(
                error.empty() ? "Cannot capture GameObject subtree" : error);
        auto validation = sentwin::scene::validate_snapshot(*snapshot_);
        if (!validation.success) {
            snapshot_.reset();
            return EditorCommandResult::failed(
                std::move(validation.error),
                EditorCommandError::InvalidSnapshot);
        }
        metadata_.name = "Delete " + snapshot_->root.name;
    } else if (!snapshot_ || !selection_) {
        return EditorCommandResult::failed(
            "Delete GameObject snapshot or selection state is unavailable",
            EditorCommandError::InvalidSnapshot);
    }
    auto result = target->delete_scene_subtree(target_id_);
    if (result.success) {
        target->apply_delete_selection(*selection_, false);
        target->mark_delete_scene_modified();
        target->trace_delete_command(
            capture ? "Execute" : "Redo", target_id_,
            sentwin::scene::estimate_memory_bytes(*snapshot_),
            subtree_object_count(snapshot_->root),
            std::chrono::duration<double, std::milli>(
                EditorCommandClock::now() - started).count());
    }
    return result;
}

} // namespace sentwin::editor
