#pragma once

#include "IEditorCommand.h"
#include "TransformCommandOperation.h"
#include "../scene/GameObjectId.h"
#include "../scene/Transform.h"

#include <cstdint>

namespace sentwin::editor {

class ITransformCommandTargetResolver :
    public virtual IEditorCommandTargetResolver {
public:
    virtual EditorCommandResult apply_transform(
        const GameObjectId& game_object_id,
        const Transform& transform) = 0;
};

bool valid_transform_snapshot(const Transform& transform) noexcept;
bool equal_transform_snapshot(
    const Transform& left,
    const Transform& right,
    float epsilon = 1.0e-5f) noexcept;

class TransformCommand final : public IEditorCommand {
public:
    TransformCommand(
        std::string scene_id,
        GameObjectId game_object_id,
        Transform before,
        Transform after,
        TransformCommandOperation operation,
        EditorCommandClock::time_point timestamp =
            EditorCommandClock::now());

    const EditorCommandMetadata& metadata() const noexcept override {
        return metadata_;
    }
    EditorCommandResult execute(EditorCommandContext& context) override;
    EditorCommandResult undo(EditorCommandContext& context) override;
    EditorCommandResult redo(EditorCommandContext& context) override;
    bool try_merge(const IEditorCommand& newer) override;
    bool has_effect() const noexcept override {
        return !equal_transform_snapshot(before_, after_);
    }

    const GameObjectId& game_object_id() const noexcept {
        return game_object_id_;
    }
    const Transform& before() const noexcept { return before_; }
    const Transform& after() const noexcept { return after_; }
    TransformCommandOperation operation() const noexcept {
        return operation_;
    }

private:
    EditorCommandResult apply(
        EditorCommandContext& context,
        const Transform& transform) const;

    EditorCommandMetadata metadata_;
    GameObjectId game_object_id_;
    Transform before_;
    Transform after_;
    TransformCommandOperation operation_ =
        TransformCommandOperation::Position;
};

} // namespace sentwin::editor
