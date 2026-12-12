#pragma once

#include "IEditorCommand.h"
#include "EditorSelection.h"
#include "../scene/LegacyModelConversion.h"

namespace sentwin::editor {

class EditorCommandStack;

class ILegacyModelConversionResolver : public virtual IEditorCommandTargetResolver {
public:
    virtual Scene* legacy_model_conversion_scene() = 0;
    virtual bool legacy_model_conversion_selected(const GameObjectId&) const = 0;
    virtual EditorSelection prepare_legacy_model_owner_selection(const GameObjectId&) const = 0;
    virtual void publish_legacy_model_owner_selection(EditorSelection&&) noexcept = 0;
    virtual bool allow_legacy_model_conversion_publication() const { return true; }
};

EditorCommandResult submit_legacy_model_conversion(EditorCommandStack&, EditorCommandContext&,
    const EditorCommandScope&, scene::LegacyModelConversionPlan);

} // namespace sentwin::editor
