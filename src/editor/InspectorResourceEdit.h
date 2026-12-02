#pragma once
#include "IEditorCommand.h"
#include "../scene/GameObjectId.h"
#include <vector>
#include <string>

namespace sentwin::editor {
enum class InspectorResourceKind { Model, Mesh, Material, UITexture, UIFont, ModelMaterial };
struct InspectorUIResourceDisplay { std::string uuid,label; bool known=false,missing=false; };
struct InspectorResourceTarget {
    EditorCommandScope scope;
    GameObjectId object;
    InspectorResourceKind kind = InspectorResourceKind::Model;
    std::string stable_slot_id;
};
struct InspectorResourceAction {
    enum class Kind { None, Select, Clear, Drop } kind = Kind::None;
    // Owned bytes, consumed synchronously after drawing. Never an ImGui payload pointer.
    std::vector<char> payload;
};
struct InspectorMissingReference { std::string label, uuid, fallback, material_uuid; };
}
