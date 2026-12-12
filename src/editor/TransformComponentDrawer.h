#pragma once
#include "IEditorCommand.h"
#include "TransformCommandOperation.h"
#include "../scene/GameObjectId.h"
#include "../scene/Transform.h"
#include <array>

namespace sentwin::editor {
struct InspectorTransformTarget { EditorCommandScope scope; GameObjectId object; };
struct InspectorTransformItemEvent {
    bool activated = false, deactivated = false, enter = false, escape = false, changed = false;
};
struct InspectorTransformEdit {
    InspectorTransformTarget target;
    TransformCommandOperation operation = TransformCommandOperation::Position;
    int axis = 0;
    Transform candidate;
    InspectorTransformItemEvent event;
};
struct TransformDrawerResult {
    bool reset = false;
    std::array<InspectorTransformEdit, 9> edits;
    size_t count = 0;
};
// Borrow-free values: no Scene/Component, command stack or transaction owner.
TransformDrawerResult draw_transform_component_fields(const InspectorTransformTarget&, Transform displayed,
    bool show_reset = true);
}
