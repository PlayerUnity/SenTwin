#pragma once
#include "TransformComponentDrawer.h"
#include "EditorTransaction.h"
#include <optional>

class Scene;
namespace sentwin::editor {
struct InspectorEditResult {
    EditorCommandResult command = EditorCommandResult::no_change();
    bool cancelled_ui_drag = false;
};
// Stateless. The only Before/target/operation/changed state lives in the
// borrowed EditorEditSession; no Inspector or Gizmo transaction container.
class InspectorEditController {
public:
    static std::optional<Transform> read_local(const Scene&, const InspectorTransformTarget&, const EditorCommandScope&);
    static bool owns(const EditorEditSession&, const EditorCommandContext&, const InspectorTransformTarget&,
        EditorEditSource, TransformCommandOperation, int axis = 0);
    static bool transform_session(const EditorEditSession&);
    // Validate the shared session's stable target without submitting history.
    // Caller decides ownership; this must not finish another panel's valid edit.
    static EditorCommandResult validate_target(const Scene*, EditorEditSession&, EditorCommandContext&);
    static InspectorEditResult finish_active(const Scene*, EditorCommandStack&, EditorEditSession&, EditorCommandContext&);
    static InspectorEditResult begin(const Scene&, EditorCommandStack&, EditorEditSession&, EditorCommandContext&,
        const InspectorTransformTarget&, EditorEditSource, TransformCommandOperation, int axis = 0);
    static EditorCommandResult preview(const Scene&, EditorEditSession&, EditorCommandContext&,
        const InspectorTransformTarget&, EditorEditSource, TransformCommandOperation, int axis, const Transform&);
    static InspectorEditResult apply(const Scene&, EditorCommandStack&, EditorEditSession&, EditorCommandContext&,
        const InspectorTransformEdit&, bool editable);
    static EditorCommandResult preview_world(const Scene&, EditorEditSession&, EditorCommandContext&,
        const InspectorTransformTarget&, const glm::mat4& world);
    static EditorCommandResult reset(const Scene&, EditorCommandStack&, EditorEditSession&, EditorCommandContext&,
        const InspectorTransformTarget&, bool editable);
    static EditorCommandResult reconcile(const Scene*, EditorCommandStack&, EditorEditSession&, EditorCommandContext&,
        const GameObjectId& selected, bool editable, bool source_read_only, bool escape, bool focus_lost, bool popup);
};
}
