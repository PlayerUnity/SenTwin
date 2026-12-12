#pragma once

#include "InspectorEditController.h"
#include "InspectorPropertyEdit.h"
#include "../scene/GameObjectId.h"

#include <optional>
#include <span>
#include <variant>

class EditorSelection;

namespace sentwin::editor {
enum class InspectorSelectionProperty { Active, Layer, LightIntensity };
using InspectorSelectionValue = std::variant<bool, std::uint8_t, float>;

struct InspectorSelectionField {
    bool available = false;
    std::optional<InspectorSelectionValue> common;
};

class InspectorSelectionEdit {
public:
    static InspectorSelectionField read(const Scene&, std::span<const GameObjectId>, InspectorSelectionProperty);
    static InspectorEditResult assign(const Scene&, const EditorSelection&, EditorCommandStack&,
        EditorEditSession&, EditorCommandContext&, InspectorSelectionProperty, InspectorSelectionValue);
    static InspectorEditResult intensity(const Scene&, const EditorSelection&, EditorCommandStack&,
        EditorEditSession&, EditorCommandContext&, const InspectorPropertyItemEvent&, std::optional<float>);
    static bool active(const EditorEditSession&);
    static EditorCommandResult reconcile(const Scene*, const EditorSelection&, const EditorCommandStack&,
        EditorEditSession&, EditorCommandContext&, bool editable);
};
} // namespace sentwin::editor
