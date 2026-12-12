#pragma once

#include "../assets/AsyncRequestIdentity.h"
#include "SceneRevisionState.h"

#include <chrono>
#include <cstdint>
#include <cstddef>
#include <string>
#include <utility>
#include <optional>

namespace sentwin::editor {

struct EditorCommandScope {
    std::string project_uuid;
    std::string scene_identity;
    uint64_t scene_generation = 0;

    bool valid() const noexcept {
        return !project_uuid.empty() && !scene_identity.empty() &&
            scene_generation != 0;
    }
    bool operator==(const EditorCommandScope&) const = default;
};

using EditorCommandClock = std::chrono::steady_clock;

struct EditorCommandResult;

class IEditorCommandTargetResolver {
public:
    virtual ~IEditorCommandTargetResolver() = default;
    virtual void begin_editor_edit_preview() {}
    virtual void commit_editor_edit_preview() {}
    virtual void cancel_editor_edit_preview() {}
    virtual uint64_t current_scene_revision_state_id() const { return 0; }
    virtual uint64_t record_scene_command_mutation() { return 0; }
    virtual bool supports_scene_revision() const { return false; }
    virtual std::optional<SceneRevisionState::Snapshot> capture_scene_revision_checkpoint() const { return std::nullopt; }
    virtual void restore_scene_revision_checkpoint(const SceneRevisionState::Snapshot&) noexcept {}
    virtual bool restore_scene_command_state(uint64_t state_id) {
        (void)state_id;
        return true;
    }
    virtual void trace_editor_edit_session(const char* event) const {
        (void)event;
    }
    virtual void trace_editor_command_merge(
        const std::string& command_name,
        const std::string& merge_key) const {
        (void)command_name;
        (void)merge_key;
    }
    virtual void report_editor_command_result(
        const char* operation,
        const EditorCommandResult& result) const {
        (void)operation;
        (void)result;
    }
    virtual void trace_editor_command_result_policy(
        const char* operation,
        const EditorCommandResult& result,
        std::size_t undo_count,
        std::size_t redo_count,
        std::size_t snapshot_bytes,
        bool dangerous_operations_blocked) const {
        (void)operation;
        (void)result;
        (void)undo_count;
        (void)redo_count;
        (void)snapshot_bytes;
        (void)dangerous_operations_blocked;
    }
};

struct EditorCommandContext {
    std::string project_id;
    std::string scene_id;
    uint64_t scene_generation = 0;
    // Transient execution-only access. Commands may use this resolver with
    // stable IDs, but must never retain the pointer in command history.
    IEditorCommandTargetResolver* target_resolver = nullptr;

    bool valid() const noexcept {
        return !project_id.empty() && !scene_id.empty();
    }
    EditorCommandScope command_scope() const {
        return {project_id, scene_id, scene_generation};
    }
};

enum class EditorCommandStatus : uint8_t {
    Success,
    NoChange,
    TargetMissing,
    ComponentMissing,
    AssetMissing,
    SceneMismatch,
    ProjectMismatch,
    InvalidSnapshot,
    InvalidProperty,
    AsyncResultExpired,
    Cancelled,
    InternalError,
};

// Compatibility name for existing command implementations. New code should
// treat this as a complete result status, not as a separate error channel.
using EditorCommandError = EditorCommandStatus;

inline const char* editor_command_status_name(
    EditorCommandStatus status) noexcept {
    switch (status) {
    case EditorCommandStatus::Success: return "Success";
    case EditorCommandStatus::NoChange: return "NoChange";
    case EditorCommandStatus::TargetMissing: return "TargetMissing";
    case EditorCommandStatus::ComponentMissing: return "ComponentMissing";
    case EditorCommandStatus::AssetMissing: return "AssetMissing";
    case EditorCommandStatus::SceneMismatch: return "SceneMismatch";
    case EditorCommandStatus::ProjectMismatch: return "ProjectMismatch";
    case EditorCommandStatus::InvalidSnapshot: return "InvalidSnapshot";
    case EditorCommandStatus::InvalidProperty: return "InvalidProperty";
    case EditorCommandStatus::AsyncResultExpired: return "AsyncResultExpired";
    case EditorCommandStatus::Cancelled: return "Cancelled";
    case EditorCommandStatus::InternalError: return "InternalError";
    }
    return "InternalError";
}

struct EditorCommandResult {
    bool success = false;
    std::string error;
    EditorCommandStatus category = EditorCommandStatus::InternalError;
    std::string command_name;
    EditorCommandScope scope;
    std::string target_id;
    std::string diagnostic;
    bool reported = false;

    static EditorCommandResult ok(std::string diagnostic = {}) {
        EditorCommandResult result{
            true, {}, EditorCommandStatus::Success};
        result.diagnostic = std::move(diagnostic);
        return result;
    }
    static EditorCommandResult no_change(std::string message = {}) {
        EditorCommandResult result{
            true, message, EditorCommandStatus::NoChange};
        result.diagnostic = std::move(message);
        return result;
    }
    static EditorCommandResult cancelled(std::string message = {}) {
        EditorCommandResult result{
            true, message, EditorCommandStatus::Cancelled};
        result.diagnostic = std::move(message);
        return result;
    }
    static EditorCommandResult failed(
        std::string message,
        EditorCommandStatus category = EditorCommandStatus::InternalError) {
        EditorCommandResult result{
            false, message, category};
        result.diagnostic = std::move(message);
        return result;
    }
    bool changed() const noexcept {
        return category == EditorCommandStatus::Success;
    }
    EditorCommandStatus status() const noexcept { return category; }
    bool succeeded() const noexcept { return success; }
    bool no_change_result() const noexcept {
        return category == EditorCommandStatus::NoChange;
    }
    void attach_context(
        std::string name,
        EditorCommandScope command_scope,
        std::string target,
        std::string details = {}) {
        command_name = name.empty() ? "<unnamed-command>" : std::move(name);
        scope = std::move(command_scope);
        target_id = target.empty() ? "<no-target>" : std::move(target);
        if (!details.empty()) diagnostic = std::move(details);
        else if (diagnostic.empty()) diagnostic = error;
        if (diagnostic.empty()) diagnostic = editor_command_status_name(category);
    }
};

inline EditorCommandResult validate_command_scope(
    const EditorCommandScope& expected,
    const EditorCommandScope& current) {
    if (!expected.valid() || !current.valid())
        return EditorCommandResult::failed(
            "Editor command Scope is invalid",
            EditorCommandError::SceneMismatch);
    if (expected.project_uuid != current.project_uuid)
        return EditorCommandResult::failed(
            "Editor command Project Scope is no longer active",
            EditorCommandError::ProjectMismatch);
    if (expected.scene_identity != current.scene_identity ||
        expected.scene_generation != current.scene_generation)
        return EditorCommandResult::failed(
            "Editor command Scene Scope is no longer active",
            EditorCommandError::SceneMismatch);
    return EditorCommandResult::ok();
}

inline EditorCommandResult validate_editor_async_result(
    const sentwin::assets::AsyncRequestIdentity& completed,
    const sentwin::assets::AsyncRequestIdentity& current) {
    auto validation = sentwin::assets::validate_async_request_identity(
        completed, current);
    return validation.success()
        ? EditorCommandResult::ok()
        : EditorCommandResult::failed(
            std::move(validation.diagnostic),
            EditorCommandStatus::AsyncResultExpired);
}

struct EditorCommandMetadata {
    std::string name;
    std::string target_scene_id;
    std::string merge_key;
    EditorCommandClock::time_point timestamp = EditorCommandClock::now();
};

enum class EditorCommandMergeSource : uint8_t {
    Discrete,
    Inspector,
    Gizmo,
    Other,
};

// Stable value identity used by EditorCommandStack before it asks a command
// to merge snapshots. Command type is checked separately with typeid.
struct EditorCommandMergeIdentity {
    std::string project_uuid;
    std::string scene_id;
    uint64_t scene_generation = 0;
    std::string game_object_id;
    uint16_t component_type = 0;
    uint32_t property_id = 0;
    std::string merge_key;
    EditorCommandMergeSource source = EditorCommandMergeSource::Discrete;

    bool valid() const noexcept {
        return !project_uuid.empty() && !scene_id.empty() &&
            scene_generation != 0 && !game_object_id.empty() &&
            !merge_key.empty();
    }
    bool operator==(const EditorCommandMergeIdentity&) const = default;
};

// Commands are retained by the history stack. Implementations must therefore
// store stable GameObjectId/asset UUID values and data snapshots, never raw
// GameObject, Component, Asset, Scene, or Project pointers.
class IEditorCommand {
public:
    virtual ~IEditorCommand() = default;

    virtual const EditorCommandMetadata& metadata() const noexcept = 0;
    virtual std::string diagnostic_target_id() const {
        const auto identity = merge_identity();
        return identity ? identity->game_object_id : std::string{};
    }
    virtual EditorCommandResult execute(EditorCommandContext& context) = 0;
    virtual EditorCommandResult undo(EditorCommandContext& context) = 0;
    virtual EditorCommandResult redo(EditorCommandContext& context) = 0;
    // Already-previewed commands may need to revalidate targets before recording.
    virtual EditorCommandResult validate_preview_commit(EditorCommandContext&) const {
        return EditorCommandResult::ok();
    }
    virtual EditorCommandResult rollback_unrecorded(EditorCommandContext& context) {
        return undo(context);
    }
    virtual std::size_t estimated_memory_bytes() const noexcept {
        return sizeof(*this);
    }
    // Snapshot/history accounting contract. The compatibility method above
    // remains available to existing commands while all stack budgeting uses
    // this explicit snapshot estimate.
    virtual std::size_t estimated_snapshot_bytes() const noexcept {
        return estimated_memory_bytes();
    }
    // Used by direct execution and transaction commit to keep validation-only
    // or no-change commands out of history.
    virtual bool has_effect() const noexcept { return true; }
    // Commands publishing an external asset reserve history and revision before
    // performing the effect. A failed effect must leave both domains intact.
    virtual bool requires_reserved_history() const noexcept { return false; }

    // Structural commands and distinct mouse gestures stay isolated by
    // default. Only commands returning a complete identity may be considered.
    virtual bool allows_automatic_merge() const noexcept { return false; }
    virtual std::optional<EditorCommandMergeIdentity> merge_identity() const {
        return std::nullopt;
    }

    // Called only after the newer command has already executed. On success,
    // this command must absorb the newer command's final snapshot so one undo
    // restores the state from before the first command. A false result must not
    // mutate this command.
    virtual bool try_merge(const IEditorCommand& newer) { return false; }

    uint64_t before_state_id() const noexcept { return before_state_id_; }
    uint64_t after_state_id() const noexcept { return after_state_id_; }
    void set_revision_transition(uint64_t before, uint64_t after) noexcept {
        before_state_id_ = before;
        after_state_id_ = after;
    }
    const EditorCommandScope& command_scope() const noexcept {
        return command_scope_;
    }
    void bind_command_scope(const EditorCommandScope& scope) noexcept {
        if (!command_scope_.valid()) command_scope_ = scope;
    }

private:
    uint64_t before_state_id_ = 0;
    uint64_t after_state_id_ = 0;
    EditorCommandScope command_scope_;
};

} // namespace sentwin::editor
