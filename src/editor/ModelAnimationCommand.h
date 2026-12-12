#pragma once

#include "IEditorCommand.h"
#include "../scene/Scene.h"

namespace sentwin::editor {

class IModelAnimationCommandResolver : public virtual IEditorCommandTargetResolver {
public:
    virtual Scene* model_animation_scene() = 0;
};

class ModelAnimationCommand final : public IEditorCommand {
public:
    using Settings = std::optional<scene::ModelAnimationPlayback>;

    ModelAnimationCommand(EditorCommandScope scope, GameObjectId root, Settings before, Settings after)
        : scope_(std::move(scope)), root_(std::move(root)), before_(std::move(before)), after_(std::move(after)) {
        metadata_.name = "Set Model Animation";
        metadata_.target_scene_id = scope_.scene_identity;
    }

    const EditorCommandMetadata& metadata() const noexcept override { return metadata_; }
    std::string diagnostic_target_id() const override { return root_.value(); }
    std::size_t estimated_snapshot_bytes() const noexcept override { return sizeof(*this) + 1024; }
    EditorCommandResult execute(EditorCommandContext& context) override { return set(context, before_, after_); }
    EditorCommandResult undo(EditorCommandContext& context) override { return set(context, after_, before_); }
    EditorCommandResult redo(EditorCommandContext& context) override { return execute(context); }

private:
    EditorCommandResult set(EditorCommandContext& context, const Settings& expected, const Settings& replacement) {
        auto valid = validate_command_scope(scope_, context.command_scope());
        if (!valid.success) return valid;
        auto* resolver = dynamic_cast<IModelAnimationCommandResolver*>(context.target_resolver);
        auto* scene = resolver ? resolver->model_animation_scene() : nullptr;
        const auto* link = scene ? scene->prefab_instance_link(root_) : nullptr;
        if (!link || link->animation != expected)
            return EditorCommandResult::failed("Model animation selection changed or its instance is unavailable");
        if (expected == replacement) return EditorCommandResult::no_change();
        if (!scene->set_model_animation(root_, replacement))
            return EditorCommandResult::failed("Model animation settings are unavailable for this instance");
        return EditorCommandResult::ok();
    }

    EditorCommandScope scope_;
    GameObjectId root_;
    Settings before_, after_;
    EditorCommandMetadata metadata_;
};

} // namespace sentwin::editor
