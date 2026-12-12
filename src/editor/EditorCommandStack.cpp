#include "EditorCommandStack.h"

#include <exception>
#include <iterator>
#include <utility>

namespace sentwin::editor {
namespace {
const std::string kEmptyCommandName;

EditorCommandResult contextualize(
    EditorCommandResult result,
    const IEditorCommand& command,
    const EditorCommandContext& context) {
    result.attach_context(
        command.metadata().name, context.command_scope(),
        command.diagnostic_target_id());
    return result;
}
}

EditorCommandStack::EditorCommandStack(
    std::size_t history_capacity,
    EditorCommandClock::duration merge_window,
    std::size_t history_memory_budget)
    : history_capacity_(history_capacity),
      history_memory_budget_(history_memory_budget),
      merge_window_(merge_window) {}

EditorCommandResult EditorCommandStack::execute(
    std::unique_ptr<IEditorCommand> command,
    EditorCommandContext& context) {
    if (!command) {
        auto result = EditorCommandResult::failed("Editor command is null");
        result.attach_context(
            "EditorCommandStack::Execute", context.command_scope(), {});
        return apply_result_policy(std::move(result), context, "Execute");
    }
    command->bind_command_scope(context.command_scope());
    const auto finish = [&](EditorCommandResult result) {
        return apply_result_policy(
            contextualize(std::move(result), *command, context),
            context, "Execute");
    };
    if (dangerous_operations_blocked_)
        return finish(EditorCommandResult::failed(
            "Editor command history is blocked after a dangerous failure"));
    if (!accepting_commands_)
        return finish(EditorCommandResult::failed(
            "Editor commands are disabled by Project lifecycle",
            EditorCommandError::ProjectMismatch));
    if (auto result = validate(*command, context); !result.success)
        return finish(std::move(result));
    if (command->requires_reserved_history()) {
        if (history_capacity_ == 0 || command->estimated_snapshot_bytes() > history_memory_budget_)
            return finish(EditorCommandResult::failed("The operation requires space for one Undo record",
                EditorCommandStatus::InvalidProperty));
        History reservation;
        try {
            reservation.emplace_back();
        } catch (const std::exception&) {
            return finish(EditorCommandResult::failed("Cannot reserve an Undo history slot", EditorCommandStatus::InvalidProperty));
        }
        auto result = run_reserved_action(*command, context, ReservedAction::Execute);
        if (!result.changed()) return finish(std::move(result));
        // The destination slot and Scene revision already exist. Publication
        // has succeeded, so the command can enter history without allocation.
        auto* recorded = command.get();
        reservation.back() = std::move(command);
        undo_history_.splice(undo_history_.end(), reservation);
        dropped_count_ += redo_history_.size();
        redo_history_.clear();
        ++state_generation_;
        automatic_merge_barrier_ = false;
        trim_to_capacity();
        return apply_result_policy(contextualize(std::move(result), *recorded, context), context, "Execute");
    }
    if (auto result = command->execute(context);
        !result.success || result.no_change_result() ||
        result.category == EditorCommandStatus::Cancelled)
        return finish(std::move(result));
    if (!command->has_effect())
        return finish(EditorCommandResult::no_change());
    const std::string name = command->metadata().name;
    const std::string target = command->diagnostic_target_id();
    auto result = record_executed(std::move(command), context, true);
    result.attach_context(name, context.command_scope(), target);
    return apply_result_policy(std::move(result), context, "Execute");
}

EditorCommandResult EditorCommandStack::undo(EditorCommandContext& context) {
    if (!can_undo()) {
        auto result = EditorCommandResult::no_change("No command to undo");
        result.attach_context(
            "EditorCommandStack::Undo", context.command_scope(), {});
        return apply_result_policy(std::move(result), context, "Undo");
    }
    IEditorCommand& command = *undo_history_.back();
    const auto finish = [&](EditorCommandResult result) {
        return apply_result_policy(
            contextualize(std::move(result), command, context),
            context, "Undo");
    };
    if (dangerous_operations_blocked_)
        return finish(EditorCommandResult::failed(
            "Editor command history is blocked after a dangerous failure"));
    if (!accepting_commands_)
        return finish(EditorCommandResult::failed(
            "Editor commands are disabled by Project lifecycle",
            EditorCommandError::ProjectMismatch));
    if (auto result = validate(command, context); !result.success)
        return finish(std::move(result));
    if (command.requires_reserved_history()) {
        auto result = run_reserved_action(command, context, ReservedAction::Undo);
        if (!result.changed()) return finish(std::move(result));
        redo_history_.splice(redo_history_.end(), undo_history_, std::prev(undo_history_.end()));
        ++state_generation_;
        return finish(std::move(result));
    }
    auto result = undo_history_.back()->undo(context);
    if (!result.success || result.no_change_result() ||
        result.category == EditorCommandStatus::Cancelled)
        return finish(std::move(result));
    if (context.target_resolver && context.target_resolver->supports_scene_revision() &&
        !context.target_resolver->restore_scene_command_state(
            undo_history_.back()->before_state_id())) {
        const auto rollback = undo_history_.back()->redo(context);
        return finish(EditorCommandResult::failed(rollback.success
            ? "Undo Revision update failed; command was rolled back"
            : "Undo Revision update and command rollback both failed"));
    }
    auto completed = contextualize(std::move(result), command, context);
    redo_history_.push_back(std::move(undo_history_.back()));
    undo_history_.pop_back();
    ++state_generation_;
    return apply_result_policy(std::move(completed), context, "Undo");
}

EditorCommandResult EditorCommandStack::redo(EditorCommandContext& context) {
    if (!can_redo()) {
        auto result = EditorCommandResult::no_change("No command to redo");
        result.attach_context(
            "EditorCommandStack::Redo", context.command_scope(), {});
        return apply_result_policy(std::move(result), context, "Redo");
    }
    IEditorCommand& command = *redo_history_.back();
    const auto finish = [&](EditorCommandResult result) {
        return apply_result_policy(
            contextualize(std::move(result), command, context),
            context, "Redo");
    };
    if (dangerous_operations_blocked_)
        return finish(EditorCommandResult::failed(
            "Editor command history is blocked after a dangerous failure"));
    if (!accepting_commands_)
        return finish(EditorCommandResult::failed(
            "Editor commands are disabled by Project lifecycle",
            EditorCommandError::ProjectMismatch));
    if (auto result = validate(command, context); !result.success)
        return finish(std::move(result));
    if (command.requires_reserved_history()) {
        auto result = run_reserved_action(command, context, ReservedAction::Redo);
        if (!result.changed()) return finish(std::move(result));
        undo_history_.splice(undo_history_.end(), redo_history_, std::prev(redo_history_.end()));
        ++state_generation_;
        auto completed = contextualize(std::move(result), command, context);
        trim_to_capacity();
        return apply_result_policy(std::move(completed), context, "Redo");
    }
    auto result = redo_history_.back()->redo(context);
    if (!result.success || result.no_change_result() ||
        result.category == EditorCommandStatus::Cancelled)
        return finish(std::move(result));
    if (context.target_resolver && context.target_resolver->supports_scene_revision() &&
        !context.target_resolver->restore_scene_command_state(
            redo_history_.back()->after_state_id())) {
        const auto rollback = redo_history_.back()->undo(context);
        return finish(EditorCommandResult::failed(rollback.success
            ? "Redo Revision update failed; command was rolled back"
            : "Redo Revision update and command rollback both failed"));
    }
    auto completed = contextualize(std::move(result), command, context);
    undo_history_.push_back(std::move(redo_history_.back()));
    redo_history_.pop_back();
    ++state_generation_;
    trim_to_capacity();
    return apply_result_policy(std::move(completed), context, "Redo");
}

EditorCommandResult EditorCommandStack::run_reserved_action(IEditorCommand& command, EditorCommandContext& context,
    ReservedAction action) {
    auto* resolver = context.target_resolver;
    const auto checkpoint = resolver ? resolver->capture_scene_revision_checkpoint() : std::nullopt;
    if (!checkpoint || !checkpoint->current_state_id)
        return EditorCommandResult::failed("Scene Revision checkpoint is unavailable", EditorCommandStatus::InvalidProperty);
    bool reserved = true;
    const auto release = [&] {
        if (!reserved) return;
        reserved = false;
        resolver->restore_scene_revision_checkpoint(*checkpoint);
    };
    try {
        if (action == ReservedAction::Execute) {
            const auto next = resolver->record_scene_command_mutation();
            if (!next || next == checkpoint->current_state_id) {
                release();
                return EditorCommandResult::failed("Cannot reserve Scene Revision for the command", EditorCommandStatus::InvalidProperty);
            }
            command.set_revision_transition(checkpoint->current_state_id, next);
        } else {
            const auto next = action == ReservedAction::Undo ? command.before_state_id() : command.after_state_id();
            if (!next || !resolver->restore_scene_command_state(next)) {
                release();
                return EditorCommandResult::failed("Cannot stage Scene Revision for history replay", EditorCommandStatus::InvalidProperty);
            }
        }
        auto result = action == ReservedAction::Execute ? command.execute(context)
            : action == ReservedAction::Undo ? command.undo(context) : command.redo(context);
        if (!result.changed()) release();
        return result;
    } catch (const std::exception& error) {
        release();
        return EditorCommandResult::failed(error.what(), EditorCommandStatus::InvalidProperty);
    }
}

EditorCommandResult EditorCommandStack::skip_next_undo(
    EditorCommandContext& context) {
    if (!can_undo()) {
        auto result = EditorCommandResult::no_change("No command to skip");
        result.attach_context(
            "EditorCommandStack::SkipUndo", context.command_scope(), {});
        return apply_result_policy(std::move(result), context, "SkipUndo");
    }
    if (auto validation = validate(*undo_history_.back(), context);
        !validation.success) {
        return apply_result_policy(
            contextualize(std::move(validation), *undo_history_.back(), context),
            context, "SkipUndo");
    }
    auto result = contextualize(
        EditorCommandResult::ok(), *undo_history_.back(), context);
    undo_history_.pop_back();
    ++dropped_count_;
    ++state_generation_;
    automatic_merge_barrier_ = true;
    return apply_result_policy(std::move(result), context, "SkipUndo");
}

EditorCommandResult EditorCommandStack::skip_next_redo(
    EditorCommandContext& context) {
    if (!can_redo()) {
        auto result = EditorCommandResult::no_change("No command to skip");
        result.attach_context(
            "EditorCommandStack::SkipRedo", context.command_scope(), {});
        return apply_result_policy(std::move(result), context, "SkipRedo");
    }
    if (auto validation = validate(*redo_history_.back(), context);
        !validation.success) {
        return apply_result_policy(
            contextualize(std::move(validation), *redo_history_.back(), context),
            context, "SkipRedo");
    }
    auto result = contextualize(
        EditorCommandResult::ok(), *redo_history_.back(), context);
    redo_history_.pop_back();
    ++dropped_count_;
    ++state_generation_;
    return apply_result_policy(std::move(result), context, "SkipRedo");
}

void EditorCommandStack::clear() {
    dropped_count_ += undo_history_.size() + redo_history_.size();
    undo_history_.clear();
    redo_history_.clear();
    automatic_merge_barrier_ = false;
    dangerous_operations_blocked_ = false;
    ++state_generation_;
}

EditorCommandResult EditorCommandStack::apply_result_policy(
    EditorCommandResult result,
    EditorCommandContext& context,
    const char* operation) {
    switch (result.category) {
    case EditorCommandStatus::SceneMismatch:
    case EditorCommandStatus::ProjectMismatch:
        clear();
        break;
    case EditorCommandStatus::InvalidSnapshot:
    case EditorCommandStatus::InternalError:
        dangerous_operations_blocked_ = true;
        break;
    default:
        break;
    }
    if (context.target_resolver) {
        context.target_resolver->trace_editor_command_result_policy(
            operation, result, undo_history_.size(), redo_history_.size(),
            history_memory_bytes(), dangerous_operations_blocked_);
        context.target_resolver->report_editor_command_result(
            operation, result);
        result.reported = true;
    }
    return result;
}

void EditorCommandStack::set_scope(
    std::string project_id, std::string scene_id) {
    if (project_id_ == project_id && scene_id_ == scene_id) return;
    clear();
    project_id_ = std::move(project_id);
    scene_id_ = std::move(scene_id);
    scope_ = {project_id_, scene_id_, 0};
}

void EditorCommandStack::set_scope(EditorCommandScope scope) {
    if (scope_ == scope) return;
    clear();
    scope_ = std::move(scope);
    project_id_ = scope_.project_uuid;
    scene_id_ = scope_.scene_identity;
}

void EditorCommandStack::invalidate_command_scope() {
    clear();
    scope_ = {};
    project_id_.clear();
    scene_id_.clear();
}

void EditorCommandStack::set_history_capacity(std::size_t capacity) {
    history_capacity_ = capacity;
    trim_to_capacity();
    if (capacity == 0) redo_history_.clear();
}

void EditorCommandStack::set_history_memory_budget(std::size_t bytes) {
    history_memory_budget_ = bytes;
    trim_to_capacity();
}

std::size_t EditorCommandStack::history_memory_bytes() const noexcept {
    return memory_bytes(undo_history_) + memory_bytes(redo_history_);
}

EditorCommandHistoryStatistics EditorCommandStack::statistics() const noexcept {
    return {undo_history_.size(), redo_history_.size(), merge_count_,
        dropped_count_, history_memory_bytes(), state_generation_};
}

const std::string& EditorCommandStack::next_undo_name() const noexcept {
    return can_undo() ? undo_history_.back()->metadata().name : kEmptyCommandName;
}

const std::string& EditorCommandStack::next_redo_name() const noexcept {
    return can_redo() ? redo_history_.back()->metadata().name : kEmptyCommandName;
}

EditorCommandResult EditorCommandStack::record_executed(
    std::unique_ptr<IEditorCommand> command,
    EditorCommandContext& context,
    bool allow_automatic_merge) {
    if (!command) return EditorCommandResult::failed("Editor command is null");
    command->bind_command_scope(context.command_scope());
    if (auto result = validate(*command, context); !result.success) {
        const auto rollback = command->rollback_unrecorded(context);
        if (!rollback.success)
            return EditorCommandResult::failed(
                result.error + "; command rollback also failed");
        return result;
    }
    if (!command->has_effect()) return EditorCommandResult::no_change();

    const auto& metadata = command->metadata();
    const bool revision_enabled = context.target_resolver &&
        context.target_resolver->supports_scene_revision();
    const uint64_t before_state = revision_enabled
        ? context.target_resolver->current_scene_revision_state_id() : 0;
    const uint64_t after_state = revision_enabled
        ? context.target_resolver->record_scene_command_mutation() : 0;
    if (revision_enabled && (before_state == 0 || after_state == 0)) {
        const auto rollback = command->rollback_unrecorded(context);
        return EditorCommandResult::failed(rollback.success
            ? "Command Revision allocation failed; command was rolled back"
            : "Command Revision allocation and rollback both failed");
    }
    command->set_revision_transition(before_state, after_state);
    dropped_count_ += redo_history_.size();
    redo_history_.clear();
    ++state_generation_;
    if (history_capacity_ == 0) return EditorCommandResult::ok();
    const std::size_t command_bytes = command->estimated_snapshot_bytes();
    if (command_bytes > history_memory_budget_) {
        ++dropped_count_;
        return EditorCommandResult::ok(
            "Command executed but its snapshot exceeds the Undo memory budget; operation is not undoable");
    }
    if (allow_automatic_merge && !automatic_merge_barrier_ &&
        !undo_history_.empty() && command->allows_automatic_merge()) {
        auto& previous = undo_history_.back();
        const auto& previous_metadata = previous->metadata();
        const auto previous_identity = previous->merge_identity();
        const auto identity = command->merge_identity();
        const bool ordered = metadata.timestamp >= previous_metadata.timestamp;
        const bool within_window = ordered &&
            metadata.timestamp - previous_metadata.timestamp <= merge_window_;
        if (previous->allows_automatic_merge() && previous_identity && identity &&
            previous_identity->valid() && *previous_identity == *identity &&
            typeid(*previous) == typeid(*command) && within_window &&
            previous->try_merge(*command)) {
            previous->set_revision_transition(
                previous->before_state_id(), after_state);
            ++merge_count_;
            ++state_generation_;
            if (context.target_resolver) {
                context.target_resolver->trace_editor_command_merge(
                    metadata.name, metadata.merge_key);
            }
            trim_to_capacity();
            return EditorCommandResult::ok();
        }
    }

    undo_history_.push_back(std::move(command));
    ++state_generation_;
    automatic_merge_barrier_ = false;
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
    if (context.project_id != project_id_)
        return EditorCommandResult::failed(
            "Editor command Project scope is no longer active",
            EditorCommandError::ProjectMismatch);
    if (context.scene_id != scene_id_)
        return EditorCommandResult::failed(
            "Editor command Scene scope is no longer active",
            EditorCommandError::SceneMismatch);
    if (scope_.scene_generation != 0) {
        if (auto scope_result = validate_command_scope(
                scope_, context.command_scope()); !scope_result.success)
            return scope_result;
    }
    if (command.command_scope().valid()) {
        if (auto scope_result = validate_command_scope(
                command.command_scope(), context.command_scope());
            !scope_result.success) return scope_result;
    }
    const auto& metadata = command.metadata();
    if (metadata.name.empty())
        return EditorCommandResult::failed("Editor command name is empty");
    if (metadata.target_scene_id.empty() || metadata.target_scene_id != scene_id_)
        return EditorCommandResult::failed(
            "Editor command targets a different Scene",
            EditorCommandError::SceneMismatch);
    return EditorCommandResult::ok();
}

void EditorCommandStack::trim_to_capacity() {
    while (undo_history_.size() > history_capacity_) {
        undo_history_.pop_front();
        ++dropped_count_;
        ++state_generation_;
    }
    while (redo_history_.size() > history_capacity_) {
        redo_history_.pop_front();
        ++dropped_count_;
        ++state_generation_;
    }
    while (!undo_history_.empty() &&
           history_memory_bytes() > history_memory_budget_) {
        undo_history_.pop_front();
        ++dropped_count_;
        ++state_generation_;
    }
    while (!redo_history_.empty() &&
           history_memory_bytes() > history_memory_budget_) {
        redo_history_.pop_front();
        ++dropped_count_;
        ++state_generation_;
    }
}

std::size_t EditorCommandStack::memory_bytes(const History& history) const noexcept {
    std::size_t bytes = 0;
    for (const auto& command : history)
        if (command) bytes += command->estimated_snapshot_bytes();
    return bytes;
}

} // namespace sentwin::editor
