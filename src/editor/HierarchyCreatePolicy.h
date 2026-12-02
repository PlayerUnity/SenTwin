#pragma once

#include "IEditorCommand.h"
#include "../scene/GameObjectId.h"

#include <utility>

namespace sentwin::editor {

enum class HierarchyCreateRegion { ObjectRow, Background };

struct HierarchyCreateTarget {
    EditorCommandScope scope;
    GameObjectId parent_id;
};

inline HierarchyCreateTarget hierarchy_create_target(
    EditorCommandScope scope,
    HierarchyCreateRegion region,
    const GameObjectId& row_id = {}) {
    return {std::move(scope),
        region == HierarchyCreateRegion::ObjectRow ? row_id : GameObjectId{}};
}

template <typename ParentExists>
EditorCommandResult validate_hierarchy_create_target(
    const HierarchyCreateTarget& target,
    const EditorCommandScope& current_scope,
    ParentExists&& parent_exists) {
    auto scope_result = validate_command_scope(target.scope, current_scope);
    if (!scope_result.success) return scope_result;
    if (target.parent_id.valid() && !parent_exists(target.parent_id))
        return EditorCommandResult::failed(
            "Hierarchy create Parent no longer exists",
            EditorCommandError::TargetMissing);
    return EditorCommandResult::ok();
}

// A row click belongs exclusively to its item popup. The background button
// explicitly forwards its own right click because NoOpenOverItems ignores it.
inline bool hierarchy_background_context_requested(
    bool background_right_clicked, bool row_right_clicked) {
    return background_right_clicked && !row_right_clicked;
}

} // namespace sentwin::editor
