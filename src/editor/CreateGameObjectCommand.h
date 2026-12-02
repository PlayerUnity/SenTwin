#pragma once

#include "IEditorCommand.h"
#include "../scene/GameObjectSnapshot.h"

#include <optional>

namespace sentwin::editor {

class ICreateGameObjectCommandTargetResolver :
    public virtual IEditorCommandTargetResolver {
public:
    virtual EditorCommandResult restore_game_object(
        const GameObjectSnapshot& snapshot) = 0;
    virtual EditorCommandResult remove_created_game_object(
        const GameObjectId& game_object_id,
        GameObjectSnapshot& removed_snapshot) = 0;
    virtual bool game_object_exists(const GameObjectId& game_object_id) const = 0;
    virtual void select_game_object_after_command(
        const GameObjectId& game_object_id) = 0;
};

class CreateGameObjectCommand final : public IEditorCommand {
public:
    CreateGameObjectCommand(
        std::string scene_id,
        GameObjectSnapshot snapshot,
        GameObjectId previous_selection = {},
        EditorCommandClock::time_point timestamp =
            EditorCommandClock::now());

    const EditorCommandMetadata& metadata() const noexcept override {
        return metadata_;
    }
    std::string diagnostic_target_id() const override {
        return snapshot_.id.value();
    }
    EditorCommandResult execute(EditorCommandContext& context) override;
    EditorCommandResult undo(EditorCommandContext& context) override;
    EditorCommandResult redo(EditorCommandContext& context) override;

    const GameObjectSnapshot& snapshot() const noexcept { return snapshot_; }

private:
    ICreateGameObjectCommandTargetResolver* resolver(
        EditorCommandContext& context) const;

    EditorCommandMetadata metadata_;
    GameObjectSnapshot snapshot_;
    GameObjectId previous_selection_;
};

} // namespace sentwin::editor
