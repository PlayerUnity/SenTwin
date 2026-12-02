#pragma once
#include "IEditorCommand.h"
#include "../scene/GameObjectId.h"
#include "../scene/ComponentProperty.h"

namespace sentwin::editor {
struct InspectorPropertyTarget {
    EditorCommandScope scope;
    GameObjectId object;
    ComponentType component;
};
struct InspectorPropertyItemEvent {
    bool activated = false, deactivated = false, enter = false, escape = false, changed = false;
    bool discrete = false; // a Combo selection may be delivered after its opener deactivated
};
struct InspectorPropertyEdit {
    InspectorPropertyTarget target;
    sentwin::scene::ComponentPropertyId property;
    sentwin::scene::ComponentPropertyValue candidate;
    InspectorPropertyItemEvent event;
};
// Snapshot the last ImGui item immediately; the returned operation owns values.
InspectorPropertyEdit capture_inspector_property_item(const InspectorPropertyTarget& target,
    sentwin::scene::ComponentPropertyId property, sentwin::scene::ComponentPropertyValue candidate,
    bool changed, bool discrete = false);
} // namespace sentwin::editor
