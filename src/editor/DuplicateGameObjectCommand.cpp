#include "DuplicateGameObjectCommand.h"

#include <limits>
#include <chrono>
#include <utility>

namespace {
struct DuplicateSnapshotStatistics {
    std::size_t objects = 0;
    std::size_t resource_references = 0;
};

void accumulate_statistics(
    const sentwin::scene::GameObjectSubtreeNodeSnapshot& node,
    DuplicateSnapshotStatistics& result) {
    ++result.objects;
    for (const auto& component : node.components) {
        if (const auto* renderer =
                std::get_if<sentwin::scene::MeshRendererSnapshot>(&component)) {
            result.resource_references += renderer->mesh_ref.valid() ? 1 : 0;
            result.resource_references +=
                renderer->material_ref.valid() ? 1 : 0;
        } else if (const auto* model =
                       std::get_if<sentwin::scene::ModelSnapshot>(&component)) {
            result.resource_references += model->model_ref.valid() ? 1 : 0;
        }
    }
    for (const auto& child : node.children)
        accumulate_statistics(child, result);
}
}

namespace sentwin::editor {

DuplicateGameObjectCommand::DuplicateGameObjectCommand(
    std::string project_id, std::string scene_id, GameObjectId source_id,
    EditorCommandClock::time_point timestamp)
    : project_id_(std::move(project_id)), source_id_(std::move(source_id)) {
    metadata_.name = "Duplicate GameObject";
    metadata_.target_scene_id = std::move(scene_id);
    metadata_.timestamp = timestamp;
}

DuplicateGameObjectCommand::DuplicateGameObjectCommand(
    std::string project_id, std::string scene_id,
    sentwin::scene::GameObjectSubtreeSnapshot clipboard_source,
    GameObjectId target_parent_id, std::size_t target_sibling_index)
    : project_id_(std::move(project_id)),
      source_id_(clipboard_source.root_id),
      clipboard_source_(std::move(clipboard_source)),
      target_parent_id_(std::move(target_parent_id)),
      target_sibling_index_(target_sibling_index) {
    metadata_.name = "Paste GameObject";
    metadata_.target_scene_id = std::move(scene_id);
    metadata_.timestamp = EditorCommandClock::now();
}

EditorCommandResult DuplicateGameObjectCommand::execute(
    EditorCommandContext& context) {
    const auto started = EditorCommandClock::now();
    if (auto scope = validate_scope(context); !scope.success) return scope;
    auto* target = resolver(context);
    if (target == nullptr)
        return EditorCommandResult::failed(
            "Duplicate GameObject Scene resolver is unavailable");
    if (duplicate_snapshot_)
        return EditorCommandResult::failed(
            "Duplicate GameObject command was already executed",
            EditorCommandError::InvalidSnapshot);
    if (!source_id_.valid())
        return EditorCommandResult::failed(
            "Duplicate GameObject source ID is invalid",
            EditorCommandError::TargetMissing);
    if (!clipboard_source_ && !target->duplicate_game_object_exists(source_id_))
        return EditorCommandResult::failed(
            "Duplicate GameObject source no longer exists",
            EditorCommandError::TargetMissing);

    selection_ = target->capture_duplicate_selection();
    std::string error;
    auto source = clipboard_source_
        ? clipboard_source_
        : target->capture_duplicate_source(source_id_, &error);
    if (!source)
        return EditorCommandResult::failed(
            error.empty() ? "Cannot capture duplicate source subtree" : error,
            EditorCommandError::InvalidSnapshot);
    auto source_validation = sentwin::scene::validate_snapshot(*source);
    if (!source_validation.success)
        return EditorCommandResult::failed(
            std::move(source_validation.error),
            EditorCommandError::InvalidSnapshot);

    if (!clipboard_source_) target_parent_id_ = source->original_parent_id;
    if (!clipboard_source_ && source->original_sibling_index ==
        std::numeric_limits<std::size_t>::max())
        return EditorCommandResult::failed(
            "Duplicate GameObject source sibling position is invalid",
            EditorCommandError::InvalidSnapshot);
    if (!clipboard_source_)
        target_sibling_index_ = source->original_sibling_index + 1;
    if (target_parent_id_.valid() &&
        !target->duplicate_game_object_exists(target_parent_id_))
        return EditorCommandResult::failed(
            "Duplicate GameObject target parent no longer exists",
            EditorCommandError::TargetMissing);

    auto cloned = target->clone_duplicate_source(*source, &error);
    if (!cloned)
        return EditorCommandResult::failed(
            error.empty() ? "Cannot clone duplicate source subtree" : error,
            EditorCommandError::InvalidSnapshot);
    auto clone_validation = sentwin::scene::validate_cloned_snapshot(
        *source, cloned->snapshot, cloned->source_to_duplicate);
    if (!clone_validation.success)
        return EditorCommandResult::failed(
            std::move(clone_validation.error),
            EditorCommandError::InvalidSnapshot);

    cloned->snapshot.original_parent_id = target_parent_id_;
    cloned->snapshot.original_sibling_index = target_sibling_index_;
    cloned->snapshot.root.parent_id = target_parent_id_;
    auto placement_validation =
        sentwin::scene::validate_snapshot(cloned->snapshot);
    if (!placement_validation.success)
        return EditorCommandResult::failed(
            std::move(placement_validation.error),
            EditorCommandError::InvalidSnapshot);

    duplicate_root_id_ = cloned->snapshot.root_id;
    source_to_duplicate_ = std::move(cloned->source_to_duplicate);
    duplicate_snapshot_ = std::move(cloned->snapshot);
    metadata_.name = std::string(clipboard_source_ ? "Paste " : "Duplicate ") +
        source->root.name;
    clipboard_source_.reset();
    auto result = restore_saved_copy(context);
    if (!result.success) {
        duplicate_snapshot_.reset();
        source_to_duplicate_.clear();
        duplicate_root_id_ = {};
        selection_.reset();
    } else {
        DuplicateSnapshotStatistics statistics;
        accumulate_statistics(duplicate_snapshot_->root, statistics);
        target->trace_duplicate_command(
            "Execute", duplicate_root_id_,
            sentwin::scene::estimate_memory_bytes(*duplicate_snapshot_),
            statistics.objects, statistics.resource_references,
            std::chrono::duration<double, std::milli>(
                EditorCommandClock::now() - started).count());
    }
    return result;
}

EditorCommandResult DuplicateGameObjectCommand::undo(
    EditorCommandContext& context) {
    const auto started = EditorCommandClock::now();
    if (auto scope = validate_scope(context); !scope.success) return scope;
    auto* target = resolver(context);
    if (target == nullptr)
        return EditorCommandResult::failed(
            "Duplicate GameObject Scene resolver is unavailable");
    if (!duplicate_snapshot_ || !duplicate_root_id_.valid() || !selection_)
        return EditorCommandResult::failed(
            "Duplicate GameObject snapshot is unavailable",
            EditorCommandError::InvalidSnapshot);
    if (!target->duplicate_game_object_exists(duplicate_root_id_))
        return EditorCommandResult::failed(
            "Duplicated GameObject no longer exists",
            EditorCommandError::TargetMissing);
    auto result = target->delete_duplicate_subtree(duplicate_root_id_);
    if (result.success) {
        target->apply_duplicate_selection(
            *selection_, duplicate_root_id_, true);
        target->mark_duplicate_scene_modified();
        DuplicateSnapshotStatistics statistics;
        accumulate_statistics(duplicate_snapshot_->root, statistics);
        target->trace_duplicate_command(
            "Undo", duplicate_root_id_,
            sentwin::scene::estimate_memory_bytes(*duplicate_snapshot_),
            statistics.objects, statistics.resource_references,
            std::chrono::duration<double, std::milli>(
                EditorCommandClock::now() - started).count());
    }
    return result;
}

EditorCommandResult DuplicateGameObjectCommand::redo(
    EditorCommandContext& context) {
    const auto started = EditorCommandClock::now();
    auto result = restore_saved_copy(context);
    if (result.success) {
        auto* target = resolver(context);
        DuplicateSnapshotStatistics statistics;
        accumulate_statistics(duplicate_snapshot_->root, statistics);
        target->trace_duplicate_command(
            "Redo", duplicate_root_id_,
            sentwin::scene::estimate_memory_bytes(*duplicate_snapshot_),
            statistics.objects, statistics.resource_references,
            std::chrono::duration<double, std::milli>(
                EditorCommandClock::now() - started).count());
    }
    return result;
}

std::size_t DuplicateGameObjectCommand::estimated_memory_bytes()
    const noexcept {
    std::size_t bytes = sizeof(*this) + project_id_.capacity() +
        metadata_.name.capacity() + metadata_.target_scene_id.capacity() +
        metadata_.merge_key.capacity() + source_id_.value().capacity() +
        duplicate_root_id_.value().capacity() +
        target_parent_id_.value().capacity();
    if (duplicate_snapshot_)
        bytes += sentwin::scene::estimate_memory_bytes(*duplicate_snapshot_);
    if (clipboard_source_)
        bytes += sentwin::scene::estimate_memory_bytes(*clipboard_source_);
    bytes += source_to_duplicate_.size() *
        sizeof(sentwin::scene::GameObjectIdRemap::value_type);
    for (const auto& [source, duplicate] : source_to_duplicate_)
        bytes += source.value().capacity() + duplicate.value().capacity();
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

EditorCommandResult DuplicateGameObjectCommand::validate_scope(
    const EditorCommandContext& context) const {
    if (context.project_id != project_id_)
        return EditorCommandResult::failed(
            "Duplicate GameObject Project scope is no longer active",
            EditorCommandError::ProjectMismatch);
    if (context.scene_id != metadata_.target_scene_id)
        return EditorCommandResult::failed(
            "Duplicate GameObject Scene scope is no longer active",
            EditorCommandError::SceneMismatch);
    return EditorCommandResult::ok();
}

IDuplicateGameObjectCommandTargetResolver*
DuplicateGameObjectCommand::resolver(EditorCommandContext& context) const {
    return dynamic_cast<IDuplicateGameObjectCommandTargetResolver*>(
        context.target_resolver);
}

EditorCommandResult DuplicateGameObjectCommand::restore_saved_copy(
    EditorCommandContext& context) {
    if (auto scope = validate_scope(context); !scope.success) return scope;
    auto* target = resolver(context);
    if (target == nullptr)
        return EditorCommandResult::failed(
            "Duplicate GameObject Scene resolver is unavailable");
    if (!duplicate_snapshot_ || !duplicate_root_id_.valid() || !selection_)
        return EditorCommandResult::failed(
            "Duplicate GameObject snapshot is unavailable",
            EditorCommandError::InvalidSnapshot);
    auto validation = sentwin::scene::validate_snapshot_for_restore(
        *duplicate_snapshot_, [&](const GameObjectId& id) {
            return target->duplicate_game_object_exists(id);
        });
    if (!validation.success)
        return EditorCommandResult::failed(
            std::move(validation.error), EditorCommandError::InvalidSnapshot);
    GameObjectId restore_parent = target_parent_id_;
    const bool parent_degraded = restore_parent.valid() &&
        !target->duplicate_game_object_exists(restore_parent);
    if (parent_degraded) restore_parent = {};
    auto result = target->restore_duplicate_subtree(
        *duplicate_snapshot_, restore_parent, target_sibling_index_);
    if (result.success) {
        target->apply_duplicate_selection(
            *selection_, duplicate_root_id_, false);
        target->mark_duplicate_scene_modified();
    }
    if (result.success && parent_degraded)
        return EditorCommandResult::ok(
            "Original Parent is missing; restored duplicate at Scene Root");
    return result;
}

} // namespace sentwin::editor
