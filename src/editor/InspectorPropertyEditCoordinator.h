#pragma once
#include "InspectorPropertyEdit.h"
#include "EditorInspectorModel.h"
#include "ColliderComponentDrawer.h"
#include "RigidbodyComponentDrawer.h"
#include "../runtime/ui/RuntimeUiTypes.h"
#include "../scene/LocalLightData.h"
#include <optional>

class Scene;
namespace sentwin::editor {
class EditorCommandStack;
class EditorEditSession;
struct InspectorPropertyEditResult {
    EditorCommandResult command = EditorCommandResult::no_change();
    bool cancelled_ui_drag = false;
};
// Stateless coordination. Scene, session, stack and resolver are call borrows.
// The one EditorEditSession descriptor owns target/before/preview identity.
class InspectorPropertyEditCoordinator {
public:
    static std::optional<CameraDrawerData> read_camera(const Scene&, const InspectorPropertyTarget&, const EditorCommandScope&);
    static std::optional<DirectionalLightDrawerData> read_light(const Scene&, const InspectorPropertyTarget&, const EditorCommandScope&);
    static std::optional<sentwin::scene::PointLightData> read_point_light(const Scene&, const InspectorPropertyTarget&, const EditorCommandScope&);
    static std::optional<sentwin::scene::SpotLightData> read_spot_light(const Scene&, const InspectorPropertyTarget&, const EditorCommandScope&);
    static std::optional<ColliderDrawerData> read_collider(const Scene&, const InspectorPropertyTarget&, const EditorCommandScope&);
    static std::optional<RigidbodyDrawerData> read_rigidbody(const Scene&, const InspectorPropertyTarget&, const EditorCommandScope&);
    static std::optional<sentwin::runtime::ui::UiComponentValue> read_ui(const Scene&,const InspectorPropertyTarget&,const EditorCommandScope&);
    static InspectorPropertyEditResult finish_before_begin(EditorCommandStack&, EditorEditSession&, EditorCommandContext&);
    static InspectorPropertyEditResult apply(Scene&, EditorCommandStack&, EditorEditSession&,
        EditorCommandContext&, const InspectorPropertyEdit&, bool editable);
    static EditorCommandResult reconcile(const Scene*, EditorCommandStack&, EditorEditSession&,
        EditorCommandContext&, const GameObjectId& selected, bool editable, bool escape, bool focus_lost);
};
}
