#pragma once

#include "IEditorCommand.h"

#include <chrono>
#include <cstddef>
#include <deque>
#include <memory>
#include <string>

namespace nexus::editor {

class EditorTransaction;

class EditorCommandStack {
public:
    explicit EditorCommandStack(
        std::size_t history_capacity = 256,
        EditorCommandClock::duration merge_window = std::chrono::milliseconds(500));

    EditorCommandResult execute(
        std::unique_ptr<IEditorCommand> command,
        EditorCommandContext& context);
    EditorCommandResult undo(EditorCommandContext& context);
    EditorCommandResult redo(EditorCommandContext& context);

    void clear();
    void set_scope(std::string project_id, std::string scene_id);
    void set_history_capacity(std::size_t capacity);

    bool can_undo() const noexcept { return !undo_history_.empty(); }
    bool can_redo() const noexcept { return !redo_history_.empty(); }
    const std::string& next_undo_name() const noexcept;
    const std::string& next_redo_name() const noexcept;
    std::size_t undo_count() const noexcept { return undo_history_.size(); }
    std::size_t redo_count() const noexcept { return redo_history_.size(); }
    std::size_t history_capacity() const noexcept { return history_capacity_; }
    const std::string& project_id() const noexcept { return project_id_; }
    const std::string& scene_id() const noexcept { return scene_id_; }

private:
    friend class EditorTransaction;

    EditorCommandResult record_executed(
        std::unique_ptr<IEditorCommand> command,
        const EditorCommandContext& context,
        bool allow_automatic_merge);
    EditorCommandResult validate(
        const IEditorCommand& command,
        const EditorCommandContext& context) const;
    void trim_to_capacity();

    std::deque<std::unique_ptr<IEditorCommand>> undo_history_;
    std::deque<std::unique_ptr<IEditorCommand>> redo_history_;
    std::size_t history_capacity_ = 256;
    EditorCommandClock::duration merge_window_;
    std::string project_id_;
    std::string scene_id_;
};

} // namespace nexus::editor
