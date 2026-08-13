#include "EditorTransaction.h"

#include <utility>

namespace nexus::editor {
namespace {
const std::string kEmptyTransactionName;
}

const std::string& EditorTransaction::name() const noexcept {
    return active() ? command_->metadata().name : kEmptyTransactionName;
}

EditorCommandResult EditorTransaction::begin(
    std::unique_ptr<IEditorCommand> command,
    EditorCommandContext& context) {
    if (active()) return EditorCommandResult::failed("Editor transaction is already active");
    if (!command) return EditorCommandResult::failed("Editor transaction command is null");
    if (!context.valid() || command->metadata().name.empty() ||
        command->metadata().target_scene_id != context.scene_id) {
        return EditorCommandResult::failed("Editor transaction command or context is invalid");
    }
    if (auto result = command->execute(context); !result.success) return result;
    project_id_ = context.project_id;
    scene_id_ = context.scene_id;
    command_ = std::move(command);
    return EditorCommandResult::ok();
}

EditorCommandResult EditorTransaction::update(
    std::unique_ptr<IEditorCommand> command,
    EditorCommandContext& context) {
    if (!active()) return EditorCommandResult::failed("Editor transaction is not active");
    if (!command) return EditorCommandResult::failed("Editor transaction command is null");
    if (context.project_id != project_id_ || context.scene_id != scene_id_ ||
        command->metadata().target_scene_id != scene_id_) {
        return EditorCommandResult::failed("Editor transaction scope changed");
    }
    const auto& pending_metadata = command_->metadata();
    const auto& update_metadata = command->metadata();
    if (pending_metadata.merge_key.empty() ||
        pending_metadata.merge_key != update_metadata.merge_key) {
        return EditorCommandResult::failed("Editor transaction commands cannot merge");
    }
    if (auto result = command->execute(context); !result.success) return result;
    if (!command_->try_merge(*command)) {
        auto rollback = command->undo(context);
        if (!rollback.success)
            return EditorCommandResult::failed(
                "Editor transaction merge and rollback both failed: " + rollback.error);
        return EditorCommandResult::failed("Editor transaction command rejected update");
    }
    return EditorCommandResult::ok();
}

EditorCommandResult EditorTransaction::commit(
    EditorCommandStack& stack,
    EditorCommandContext& context) {
    if (!active()) return EditorCommandResult::failed("Editor transaction is not active");
    if (context.project_id != project_id_ || context.scene_id != scene_id_)
        return EditorCommandResult::failed("Editor transaction scope changed");
    if (auto validation = stack.validate(*command_, context); !validation.success)
        return validation;
    auto result = stack.record_executed(std::move(command_), context, false);
    if (!result.success) return result;
    project_id_.clear();
    scene_id_.clear();
    return EditorCommandResult::ok();
}

EditorCommandResult EditorTransaction::cancel(EditorCommandContext& context) {
    if (!active()) return EditorCommandResult::failed("Editor transaction is not active");
    if (context.project_id != project_id_ || context.scene_id != scene_id_)
        return EditorCommandResult::failed("Editor transaction scope changed");
    auto result = command_->undo(context);
    if (!result.success) return result;
    command_.reset();
    project_id_.clear();
    scene_id_.clear();
    return EditorCommandResult::ok();
}

} // namespace nexus::editor
