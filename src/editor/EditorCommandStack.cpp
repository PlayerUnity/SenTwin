#include "EditorCommandStack.h"

#include <utility>

namespace nexus::editor {
namespace {
const std::string kEmptyCommandName;
}

EditorCommandStack::EditorCommandStack(
    std::size_t history_capacity,
    EditorCommandClock::duration merge_window)
    : history_capacity_(history_capacity), merge_window_(merge_window) {}

EditorCommandResult EditorCommandStack::execute(
    std::unique_ptr<IEditorCommand> command,
    EditorCommandContext& context) {
    if (!command) return EditorCommandResult::failed("Editor command is null");
    if (auto result = validate(*command, context); !result.success) return result;
    if (auto result = command->execute(context); !result.success) return result;
    return record_executed(std::move(command), context, true);
}

EditorCommandResult EditorCommandStack::undo(EditorCommandContext& context) {
    if (!can_undo()) return EditorCommandResult::failed("No command to undo");
    if (auto result = validate(*undo_history_.back(), context); !result.success)
        return result;
    auto result = undo_history_.back()->undo(context);
    if (!result.success) return result;
    redo_history_.push_back(std::move(undo_history_.back()));
    undo_history_.pop_back();
    return EditorCommandResult::ok();
}

EditorCommandResult EditorCommandStack::redo(EditorCommandContext& context) {
    if (!can_redo()) return EditorCommandResult::failed("No command to redo");
    if (auto result = validate(*redo_history_.back(), context); !result.success)
        return result;
    auto result = redo_history_.back()->redo(context);
    if (!result.success) return result;
    undo_history_.push_back(std::move(redo_history_.back()));
    redo_history_.pop_back();
    trim_to_capacity();
    return EditorCommandResult::ok();
}

void EditorCommandStack::clear() {
    undo_history_.clear();
    redo_history_.clear();
}

void EditorCommandStack::set_scope(
    std::string project_id, std::string scene_id) {
    if (project_id_ == project_id && scene_id_ == scene_id) return;
    clear();
    project_id_ = std::move(project_id);
    scene_id_ = std::move(scene_id);
}

void EditorCommandStack::set_history_capacity(std::size_t capacity) {
    history_capacity_ = capacity;
    trim_to_capacity();
    if (capacity == 0) redo_history_.clear();
}

const std::string& EditorCommandStack::next_undo_name() const noexcept {
    return can_undo() ? undo_history_.back()->metadata().name : kEmptyCommandName;
}

const std::string& EditorCommandStack::next_redo_name() const noexcept {
    return can_redo() ? redo_history_.back()->metadata().name : kEmptyCommandName;
}

EditorCommandResult EditorCommandStack::record_executed(
    std::unique_ptr<IEditorCommand> command,
    const EditorCommandContext& context,
    bool allow_automatic_merge) {
    if (!command) return EditorCommandResult::failed("Editor command is null");
    if (auto result = validate(*command, context); !result.success) return result;

    redo_history_.clear();
    if (history_capacity_ == 0) return EditorCommandResult::ok();

    const auto& metadata = command->metadata();
    if (allow_automatic_merge && !undo_history_.empty() &&
        !metadata.merge_key.empty()) {
        auto& previous = undo_history_.back();
        const auto& previous_metadata = previous->metadata();
        const bool ordered = metadata.timestamp >= previous_metadata.timestamp;
        const bool within_window = ordered &&
            metadata.timestamp - previous_metadata.timestamp <= merge_window_;
        if (previous_metadata.target_scene_id == metadata.target_scene_id &&
            previous_metadata.merge_key == metadata.merge_key && within_window &&
            previous->try_merge(*command)) {
            return EditorCommandResult::ok();
        }
    }

    undo_history_.push_back(std::move(command));
    trim_to_capacity();
    return EditorCommandResult::ok();
}

EditorCommandResult EditorCommandStack::validate(
    const IEditorCommand& command,
    const EditorCommandContext& context) const {
    if (!context.valid())
        return EditorCommandResult::failed("Editor command context is invalid");
    if (project_id_.empty() || scene_id_.empty())
        return EditorCommandResult::failed("Editor command stack scope is not set");
    if (context.project_id != project_id_ || context.scene_id != scene_id_)
        return EditorCommandResult::failed("Editor command context does not match stack scope");
    const auto& metadata = command.metadata();
    if (metadata.name.empty())
        return EditorCommandResult::failed("Editor command name is empty");
    if (metadata.target_scene_id.empty() || metadata.target_scene_id != scene_id_)
        return EditorCommandResult::failed("Editor command targets a different Scene");
    return EditorCommandResult::ok();
}

void EditorCommandStack::trim_to_capacity() {
    while (undo_history_.size() > history_capacity_) undo_history_.pop_front();
    while (redo_history_.size() > history_capacity_) redo_history_.pop_front();
}

} // namespace nexus::editor
