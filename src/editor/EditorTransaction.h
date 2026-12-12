#pragma once

#include "EditorCommandStack.h"
#include "TransformCommandOperation.h"
#include "../scene/Component.h"
#include "../scene/ComponentPropertyId.h"
#include "../scene/GameObjectId.h"

#include <any>
#include <memory>
#include <optional>

namespace sentwin::editor {

enum class EditorEditSessionState : uint8_t {
    Idle,
    Editing,
    Committing,
    Cancelling,
};

enum class EditorEditSource : uint8_t {
    Other,
    Inspector,
    Gizmo,
    InspectorSelection,
};

using EditorEditValue = std::any;

struct EditorEditSessionStats {
    uint64_t began = 0;
    uint64_t committed = 0;
    uint64_t cancelled = 0;
    uint64_t no_change = 0;
    uint64_t invalid_scope = 0;
    uint64_t duplicate_commit_prevented = 0;
};

struct EditorEditDescriptor {
    std::string project_uuid;
    std::string scene_id;
    std::uint64_t scene_generation = 0;
    GameObjectId game_object_id;
    ComponentType component_type = ComponentType::Unknown;
    std::optional<sentwin::scene::ComponentPropertyId> property_id;
    std::optional<TransformCommandOperation> transform_operation;
    std::string merge_key;
    EditorEditSource source = EditorEditSource::Other;
    EditorEditValue before_value;
};

class EditorEditSession {
public:
    bool active() const noexcept {
        return state_ != EditorEditSessionState::Idle;
    }
    EditorEditSessionState state() const noexcept { return state_; }
    const EditorEditDescriptor& descriptor() const noexcept {
        return descriptor_;
    }
    const EditorEditValue& preview_value() const noexcept {
        return preview_value_;
    }
    bool changed() const noexcept { return changed_; }
    EditorCommandClock::time_point started_at() const noexcept {
        return started_at_;
    }
    const std::string& name() const noexcept;
    const EditorEditSessionStats& stats() const noexcept { return stats_; }

    EditorCommandResult begin_edit(
        EditorEditDescriptor descriptor,
        std::unique_ptr<IEditorCommand> command,
        EditorCommandContext& context);
    EditorCommandResult preview_update(
        EditorEditValue preview_value,
        std::unique_ptr<IEditorCommand> command,
        EditorCommandContext& context);
    EditorCommandResult commit_edit(
        EditorCommandStack& stack,
        EditorCommandContext& context);
    EditorCommandResult cancel_edit(EditorCommandContext& context);

    // Compatibility names for command-level callers while UI code migrates
    // to the explicit EditSession vocabulary.
    EditorCommandResult begin(
        std::unique_ptr<IEditorCommand> command,
        EditorCommandContext& context);
    EditorCommandResult update(
        std::unique_ptr<IEditorCommand> command,
        EditorCommandContext& context);
    EditorCommandResult commit(
        EditorCommandStack& stack,
        EditorCommandContext& context);
    EditorCommandResult cancel(EditorCommandContext& context);

private:
    void reset() noexcept;
    bool scope_matches(const EditorCommandContext& context) const noexcept;

    std::unique_ptr<IEditorCommand> command_;
    EditorEditSessionState state_ = EditorEditSessionState::Idle;
    EditorEditDescriptor descriptor_;
    EditorEditValue preview_value_;
    EditorCommandClock::time_point started_at_{};
    bool changed_ = false;
    EditorEditSessionStats stats_;
};

using EditorTransaction = EditorEditSession;

} // namespace sentwin::editor
