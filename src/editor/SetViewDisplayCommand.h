#pragma once
#include "IEditorCommand.h"
#include "../scene/ViewDisplaySettings.h"

namespace sentwin::editor {
class IViewDisplayCommandResolver : public virtual IEditorCommandTargetResolver {
public:
    virtual EditorCommandResult write_view_display(const sentwin::scene::ViewDisplaySettings&) = 0;
};
class SetViewDisplayCommand final : public IEditorCommand {
public:
    SetViewDisplayCommand(EditorCommandScope scope, sentwin::scene::ViewDisplaySettings before,
        sentwin::scene::ViewDisplaySettings after) : scope_(std::move(scope)),before_(before),after_(after) {
        metadata_.name="Set Scene Display";metadata_.target_scene_id=scope_.scene_identity;metadata_.merge_key="scene-display";
    }
    const EditorCommandMetadata& metadata() const noexcept override {return metadata_;}
    EditorCommandResult execute(EditorCommandContext& c) override {return apply(c,after_);}
    EditorCommandResult undo(EditorCommandContext& c) override {return apply(c,before_);}
    EditorCommandResult redo(EditorCommandContext& c) override {return apply(c,after_);}
    bool has_effect() const noexcept override {return before_!=after_;}
    bool try_merge(const IEditorCommand& other) override {
        const auto* next=dynamic_cast<const SetViewDisplayCommand*>(&other);
        if(!next || next->scope_!=scope_)return false;
        after_=next->after_;return true;
    }
private:
    EditorCommandResult apply(EditorCommandContext& c,const sentwin::scene::ViewDisplaySettings& value) {
        const auto validation=validate_command_scope(scope_,c.command_scope());if(!validation.success)return validation;
        if(!sentwin::scene::valid_display_settings(value))return EditorCommandResult::failed("Invalid display settings",EditorCommandStatus::InvalidProperty);
        auto* resolver=dynamic_cast<IViewDisplayCommandResolver*>(c.target_resolver);
        return resolver ? resolver->write_view_display(value) : EditorCommandResult::failed("Scene display resolver unavailable",EditorCommandStatus::TargetMissing);
    }
    EditorCommandScope scope_;
    sentwin::scene::ViewDisplaySettings before_,after_;
    EditorCommandMetadata metadata_;
};
}
