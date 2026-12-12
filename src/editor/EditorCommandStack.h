#pragma once

#include "IEditorCommand.h"

#include <chrono>
#include <cstddef>
#include <list>
#include <memory>
#include <string>

namespace sentwin::editor {

class EditorEditSession;

struct EditorCommandHistoryStatistics {
    std::size_t undo_count = 0;
    std::size_t redo_count = 0;
    std::size_t merged_count = 0;
    std::size_t dropped_count = 0;
    std::size_t snapshot_bytes = 0;
    std::uint64_t state_generation = 0;
};

class EditorCommandStack {
public:
    explicit EditorCommandStack(
        std::size_t history_capacity = 256,
        EditorCommandClock::duration merge_window = std::chrono::milliseconds(500),
        std::size_t history_memory_budget = 64 * 1024 * 1024);

    EditorCommandResult execute(
        std::unique_ptr<IEditorCommand> command,
        EditorCommandContext& context);
    EditorCommandResult undo(EditorCommandContext& context);
    EditorCommandResult redo(EditorCommandContext& context);
    EditorCommandResult skip_next_undo(EditorCommandContext& context);
    EditorCommandResult skip_next_redo(EditorCommandContext& context);

    void clear();
    void set_scope(std::string project_id, std::string scene_id);
    void set_scope(EditorCommandScope scope);
    void invalidate_command_scope();
    void set_accepting_commands(bool accepting) noexcept {
        accepting_commands_ = accepting;
    }
    bool accepting_commands() const noexcept { return accepting_commands_; }
    bool dangerous_operations_blocked() const noexcept {
        return dangerous_operations_blocked_;
    }
    void set_history_capacity(std::size_t capacity);
    void set_history_memory_budget(std::size_t bytes);
    void break_merge_chain() noexcept { automatic_merge_barrier_ = true; }

    bool can_undo() const noexcept { return !undo_history_.empty(); }
    bool can_redo() const noexcept { return !redo_history_.empty(); }
    const std::string& next_undo_name() const noexcept;
    const std::string& next_redo_name() const noexcept;
    std::size_t undo_count() const noexcept { return undo_history_.size(); }
    std::size_t redo_count() const noexcept { return redo_history_.size(); }
    std::size_t merge_count() const noexcept { return merge_count_; }
    std::size_t dropped_count() const noexcept { return dropped_count_; }
    EditorCommandHistoryStatistics statistics() const noexcept;
    std::size_t history_capacity() const noexcept { return history_capacity_; }
    std::size_t history_memory_budget() const noexcept {
        return history_memory_budget_;
    }
    std::size_t history_memory_bytes() const noexcept;
    const std::string& project_id() const noexcept { return project_id_; }
    const std::string& scene_id() const noexcept { return scene_id_; }
    const EditorCommandScope& current_command_scope() const noexcept {
        return scope_;
    }

private:
    friend class EditorEditSession;
    enum class ReservedAction { Execute, Undo, Redo };
    using History = std::list<std::unique_ptr<IEditorCommand>>;
    EditorCommandResult run_reserved_action(IEditorCommand&, EditorCommandContext&, ReservedAction);

    EditorCommandResult record_executed(
        std::unique_ptr<IEditorCommand> command,
        EditorCommandContext& context,
        bool allow_automatic_merge);
    EditorCommandResult validate(
        const IEditorCommand& command,
        const EditorCommandContext& context) const;
    void trim_to_capacity();
    EditorCommandResult apply_result_policy(
        EditorCommandResult result,
        EditorCommandContext& context,
        const char* operation);
    std::size_t memory_bytes(const History& history) const noexcept;

    History undo_history_;
    History redo_history_;
    std::size_t history_capacity_ = 256;
    std::size_t history_memory_budget_ = 64 * 1024 * 1024;
    EditorCommandClock::duration merge_window_;
    std::string project_id_;
    std::string scene_id_;
    EditorCommandScope scope_;
    bool automatic_merge_barrier_ = false;
    std::size_t merge_count_ = 0;
    bool accepting_commands_ = true;
    bool dangerous_operations_blocked_ = false;
    std::size_t dropped_count_ = 0;
    std::uint64_t state_generation_ = 1;
};

} // namespace sentwin::editor
