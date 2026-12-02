#pragma once

#include "IEditorCommand.h"
#include "../scene/GameObjectId.h"

#include <utility>

namespace sentwin::editor {

struct HierarchyPrefabSaveRequest {
    EditorCommandScope scope;
    GameObjectId object_id;
};

inline HierarchyPrefabSaveRequest hierarchy_prefab_save_request(
    EditorCommandScope scope, GameObjectId row_id) {
    return {std::move(scope), std::move(row_id)};
}

template <typename ObjectExists>
EditorCommandResult validate_hierarchy_prefab_save_request(
    const HierarchyPrefabSaveRequest& request,
    const EditorCommandScope& current_scope,
    bool authoring_edits_allowed,
    ObjectExists&& object_exists) {
    if (!authoring_edits_allowed)
        return EditorCommandResult::cancelled(
            "Prefab saving is available only in Edit Mode");
    const auto scope = validate_command_scope(request.scope, current_scope);
    if (!scope.success) return scope;
    if (!request.object_id.valid() || !object_exists(request.object_id))
        return EditorCommandResult::failed(
            "Hierarchy Prefab save target no longer exists",
            EditorCommandError::TargetMissing);
    return EditorCommandResult::ok();
}

} // namespace sentwin::editor
