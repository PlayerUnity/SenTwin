#pragma once
#include "InspectorEditController.h"
#include "EditorPicker.h"
#include "../scene/Component.h"
#include <string>
#include <vector>
class Scene;
namespace sentwin::runtime {class RuntimeBehaviorRegistry;}
namespace sentwin::editor {
class ScriptInspectorController;
struct InspectorObjectTarget {
    EditorCommandScope scope;
    GameObjectId object;
};
struct InspectorComponentRequest {
    EditorCommandScope scope;
    GameObjectId object;
    enum class Kind { Add, Remove } kind;
    ComponentType component=ComponentType::Unknown;
    std::string choice;
};
// Stateless operation coordinator. All authorities are call-scoped borrows.
class InspectorObjectController {
public:
    static InspectorEditResult set_active(Scene&, EditorCommandStack&, EditorEditSession&, EditorCommandContext&,
        const InspectorObjectTarget&, bool active, bool editable);
    static InspectorEditResult set_layer(Scene&, EditorCommandStack&, EditorEditSession&, EditorCommandContext&,
        const InspectorObjectTarget&, uint8_t layer, bool editable);
    static std::vector<PickerItem> component_items(const Scene&,const GameObjectId&,
        const sentwin::runtime::RuntimeBehaviorRegistry*,const ScriptInspectorController*);
    static InspectorEditResult component(Scene&,EditorCommandStack&,EditorEditSession&,EditorCommandContext&,
        const InspectorComponentRequest&,const sentwin::runtime::RuntimeBehaviorRegistry*,const ScriptInspectorController*,bool editable);
};
}
