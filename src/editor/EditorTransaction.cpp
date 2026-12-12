#include "EditorTransaction.h"

#include <utility>

namespace sentwin::editor {
namespace {
const std::string kEmptyTransactionName;

EditorCommandResult contextualize_transaction(
    EditorCommandResult result,
    const IEditorCommand* command,
    const EditorCommandContext& context,
    const GameObjectId* descriptor_target = nullptr) {
    if (command != nullptr) {
        std::string target = command->diagnostic_target_id();
        if (target.empty() && descriptor_target != nullptr)
            target = descriptor_target->value();
        result.attach_context(
            command->metadata().name, context.command_scope(), target);
    }
    return result;
}
}

const std::string& EditorEditSession::name() const noexcept {
    return active() ? command_->metadata().name : kEmptyTransactionName;
}

bool EditorEditSession::scope_matches(
    const EditorCommandContext& context) const noexcept {
    return context.project_id == descriptor_.project_uuid &&
        context.scene_id == descriptor_.scene_id &&
        context.scene_generation == descriptor_.scene_generation;
}

void EditorEditSession::reset() noexcept {
    command_.reset();
    descriptor_ = {};
    preview_value_ = {};
    started_at_ = {};
    changed_ = false;
    state_ = EditorEditSessionState::Idle;
}

EditorCommandResult EditorEditSession::begin_edit(
    EditorEditDescriptor descriptor,
    std::unique_ptr<IEditorCommand> command,
    EditorCommandContext& context) {
    if (active()) {
        if (context.target_resolver)
            context.target_resolver->trace_editor_edit_session(
                "DuplicateBeginPrevented");
        return EditorCommandResult::failed("Editor transaction is already active");
    }
    if (!command) return EditorCommandResult::failed("Editor transaction command is null");
    if (!context.valid() || command->metadata().name.empty() ||
        command->metadata().target_scene_id != context.scene_id) {
        return EditorCommandResult::failed("Editor transaction command or context is invalid");
    }
    if (descriptor.project_uuid.empty())
        descriptor.project_uuid = context.project_id;
    if (descriptor.scene_id.empty()) descriptor.scene_id = context.scene_id;
    if (descriptor.scene_generation == 0)
        descriptor.scene_generation = context.scene_generation;
    if (descriptor.merge_key.empty())
        descriptor.merge_key = command->metadata().merge_key;
    if (descriptor.project_uuid != context.project_id ||
        descriptor.scene_id != context.scene_id ||
        descriptor.scene_generation != context.scene_generation) {
        ++stats_.invalid_scope;
        if (context.target_resolver)
            context.target_resolver->trace_editor_edit_session("InvalidScope");
        return EditorCommandResult::failed(
            "Editor edit session scope is invalid",
            EditorCommandError::SceneMismatch);
    }
    if (auto result = command->execute(context); !result.success) return result;
    descriptor_ = std::move(descriptor);
    preview_value_ = descriptor_.before_value;
    started_at_ = EditorCommandClock::now();
    changed_ = command->has_effect();
    command_ = std::move(command);
    state_ = EditorEditSessionState::Editing;
    if (context.target_resolver)
        context.target_resolver->begin_editor_edit_preview();
    ++stats_.began;
    if (context.target_resolver)
        context.target_resolver->trace_editor_edit_session("Began");
    return contextualize_transaction(
        EditorCommandResult::ok(), command_.get(), context,
        &descriptor_.game_object_id);
}

EditorCommandResult EditorEditSession::preview_update(
    EditorEditValue preview_value,
    std::unique_ptr<IEditorCommand> command,
    EditorCommandContext& context) {
    if (state_ != EditorEditSessionState::Editing)
        return EditorCommandResult::failed("Editor transaction is not editing");
    if (!command) return EditorCommandResult::failed("Editor transaction command is null");
    if (!scope_matches(context) ||
        command->metadata().target_scene_id != descriptor_.scene_id) {
        ++stats_.invalid_scope;
        if (context.target_resolver) {
            context.target_resolver->cancel_editor_edit_preview();
            context.target_resolver->trace_editor_edit_session("InvalidScope");
        }
        reset();
        return EditorCommandResult::failed(
            "Editor transaction scope changed",
            EditorCommandError::SceneMismatch);
    }
    const auto& pending_metadata = command_->metadata();
    const auto& update_metadata = command->metadata();
    if (pending_metadata.merge_key.empty() ||
        pending_metadata.merge_key != update_metadata.merge_key) {
        return EditorCommandResult::failed("Editor transaction commands cannot merge");
    }
    if (auto result = command->execute(context); !result.success)
        return contextualize_transaction(
            std::move(result), command.get(), context,
            &descriptor_.game_object_id);
    if (!command_->try_merge(*command)) {
        auto rollback = command->rollback_unrecorded(context);
        if (!rollback.success)
            return EditorCommandResult::failed(
                "Editor transaction merge and rollback both failed: " + rollback.error);
        return EditorCommandResult::failed("Editor transaction command rejected update");
    }
    preview_value_ = std::move(preview_value);
    changed_ = command_->has_effect();
    return contextualize_transaction(
        EditorCommandResult::ok(), command_.get(), context,
        &descriptor_.game_object_id);
}

EditorCommandResult EditorEditSession::commit_edit(
    EditorCommandStack& stack,
    EditorCommandContext& context) {
    if (state_ != EditorEditSessionState::Editing)
        {
            ++stats_.duplicate_commit_prevented;
            if (context.target_resolver)
                context.target_resolver->trace_editor_edit_session(
                    "DuplicateCommitPrevented");
            return EditorCommandResult::failed("Editor transaction is not editing");
        }
    if (!scope_matches(context)) {
        ++stats_.invalid_scope;
        if (context.target_resolver) {
            context.target_resolver->cancel_editor_edit_preview();
            context.target_resolver->trace_editor_edit_session("InvalidScope");
        }
        reset();
        return EditorCommandResult::failed(
            "Editor transaction scope changed",
            EditorCommandError::SceneMismatch);
    }
    // Widget/hidden-panel finish paths record an already-previewed command;
    // they do not go through EditorCommandStack::execute's lifecycle gate.
    // Keep the session available for the caller's normal cancellation/rollback.
    if (!stack.accepting_commands())
        return contextualize_transaction(EditorCommandResult::failed(
            "Editor edit session commit is disabled by the editor lifecycle",
            EditorCommandStatus::Cancelled), command_.get(), context,
            &descriptor_.game_object_id);
    if (auto validation = command_->validate_preview_commit(context); !validation.success) {
        validation = contextualize_transaction(std::move(validation), command_.get(), context,
            &descriptor_.game_object_id);
        auto rollback = cancel_edit(context);
        return stack.apply_result_policy(rollback.success ? std::move(validation) : std::move(rollback),
            context, "TransactionCommit");
    }
    state_ = EditorEditSessionState::Committing;
    if (!changed_ || !command_->has_effect()) {
        const std::string command_name = command_->metadata().name;
        const std::string target = descriptor_.game_object_id.value();
        auto rollback = command_->rollback_unrecorded(context);
        if (context.target_resolver)
            context.target_resolver->cancel_editor_edit_preview();
        ++stats_.no_change;
        if (context.target_resolver)
            context.target_resolver->trace_editor_edit_session("NoChange");
        reset();
        if (!rollback.success) {
            rollback.attach_context(
                command_name, context.command_scope(), target);
            return rollback;
        }
        auto result = EditorCommandResult::no_change();
        result.attach_context(
            command_name, context.command_scope(), target,
            "Transaction committed without a value change");
        return stack.apply_result_policy(
            std::move(result), context, "TransactionCommit");
    }
    if (auto validation = stack.validate(*command_, context); !validation.success) {
        validation = contextualize_transaction(
            std::move(validation), command_.get(), context,
            &descriptor_.game_object_id);
        state_ = EditorEditSessionState::Editing;
        return stack.apply_result_policy(
            std::move(validation), context, "TransactionCommit");
    }
    const std::string command_name = command_->metadata().name;
    const std::string target = descriptor_.game_object_id.value();
    auto result = stack.record_executed(std::move(command_), context, false);
    if (!result.success) {
        if (context.target_resolver)
            context.target_resolver->cancel_editor_edit_preview();
        ++stats_.cancelled;
        reset();
        result.attach_context(
            command_name, context.command_scope(), target);
        return stack.apply_result_policy(
            std::move(result), context, "TransactionCommit");
    }
    if (context.target_resolver)
        context.target_resolver->commit_editor_edit_preview();
    ++stats_.committed;
    if (context.target_resolver)
        context.target_resolver->trace_editor_edit_session("Committed");
    reset();
    result.attach_context(
        command_name, context.command_scope(), target);
    return stack.apply_result_policy(
        std::move(result), context, "TransactionCommit");
}

EditorCommandResult EditorEditSession::cancel_edit(EditorCommandContext& context) {
    if (state_ != EditorEditSessionState::Editing)
        {
            ++stats_.duplicate_commit_prevented;
            if (context.target_resolver)
                context.target_resolver->trace_editor_edit_session(
                    "DuplicateCommitPrevented");
            return EditorCommandResult::failed("Editor transaction is not editing");
        }
    state_ = EditorEditSessionState::Cancelling;
    if (!scope_matches(context)) {
        ++stats_.invalid_scope;
        if (context.target_resolver) {
            context.target_resolver->cancel_editor_edit_preview();
            context.target_resolver->trace_editor_edit_session("InvalidScope");
        }
        reset();
        return EditorCommandResult::ok();
    }
    auto result = command_->rollback_unrecorded(context);
    if (context.target_resolver)
        context.target_resolver->cancel_editor_edit_preview();
    ++stats_.cancelled;
    if (context.target_resolver)
        context.target_resolver->trace_editor_edit_session("Cancelled");
    reset();
    return result;
}

EditorCommandResult EditorEditSession::begin(
    std::unique_ptr<IEditorCommand> command,
    EditorCommandContext& context) {
    EditorEditDescriptor descriptor;
    descriptor.project_uuid = context.project_id;
    descriptor.scene_id = context.scene_id;
    descriptor.scene_generation = context.scene_generation;
    return begin_edit(std::move(descriptor), std::move(command), context);
}

EditorCommandResult EditorEditSession::update(
    std::unique_ptr<IEditorCommand> command,
    EditorCommandContext& context) {
    return preview_update({}, std::move(command), context);
}

EditorCommandResult EditorEditSession::commit(
    EditorCommandStack& stack,
    EditorCommandContext& context) {
    return commit_edit(stack, context);
}

EditorCommandResult EditorEditSession::cancel(
    EditorCommandContext& context) {
    return cancel_edit(context);
}

} // namespace sentwin::editor
