#pragma once

#include "IEditorCommand.h"
#include "../scene/GameObjectId.h"

#include <string>
#include <cstdint>

namespace sentwin::editor {

class IGameObjectPropertyCommandTargetResolver :
    public virtual IEditorCommandTargetResolver {
public:
    virtual EditorCommandResult rename_game_object(
        const GameObjectId& game_object_id,
        const std::string& name) = 0;
    virtual EditorCommandResult set_game_object_active(
        const GameObjectId& game_object_id,
        bool active) = 0;
    virtual EditorCommandResult set_game_object_layer(
        const GameObjectId& game_object_id,
        std::uint8_t layer) = 0;
};

class RenameGameObjectCommand final : public IEditorCommand {
public:
    RenameGameObjectCommand(
        std::string scene_id,
        GameObjectId game_object_id,
        std::string before,
        std::string after,
        EditorCommandClock::time_point timestamp =
            EditorCommandClock::now());

    const EditorCommandMetadata& metadata() const noexcept override {
        return metadata_;
    }
    std::string diagnostic_target_id() const override {
        return game_object_id_.value();
    }
    EditorCommandResult execute(EditorCommandContext& context) override;
    EditorCommandResult undo(EditorCommandContext& context) override;
    EditorCommandResult redo(EditorCommandContext& context) override;
    bool try_merge(const IEditorCommand& newer) override;
    bool has_effect() const noexcept override { return before_ != after_; }

private:
    EditorCommandResult apply(
        EditorCommandContext& context,
        const std::string& name) const;

    EditorCommandMetadata metadata_;
    GameObjectId game_object_id_;
    std::string before_;
    std::string after_;
};

class SetGameObjectActiveCommand final : public IEditorCommand {
public:
    SetGameObjectActiveCommand(
        std::string scene_id,
        GameObjectId game_object_id,
        bool before,
        bool after,
        EditorCommandClock::time_point timestamp =
            EditorCommandClock::now());

    const EditorCommandMetadata& metadata() const noexcept override {
        return metadata_;
    }
    std::string diagnostic_target_id() const override {
        return game_object_id_.value();
    }
    EditorCommandResult execute(EditorCommandContext& context) override;
    EditorCommandResult undo(EditorCommandContext& context) override;
    EditorCommandResult redo(EditorCommandContext& context) override;
    bool try_merge(const IEditorCommand& newer) override;
    bool has_effect() const noexcept override { return before_ != after_; }

private:
    EditorCommandResult apply(
        EditorCommandContext& context,
        bool active) const;

    EditorCommandMetadata metadata_;
    GameObjectId game_object_id_;
    bool before_ = true;
    bool after_ = true;
};

class SetGameObjectLayerCommand final : public IEditorCommand {
public:
    SetGameObjectLayerCommand(std::string scene_id, GameObjectId game_object_id,
        std::uint8_t before, std::uint8_t after);
    const EditorCommandMetadata& metadata() const noexcept override { return metadata_; }
    std::string diagnostic_target_id() const override { return game_object_id_.value(); }
    EditorCommandResult execute(EditorCommandContext& context) override;
    EditorCommandResult undo(EditorCommandContext& context) override;
    EditorCommandResult redo(EditorCommandContext& context) override;
    bool try_merge(const IEditorCommand&) override { return false; }
    bool has_effect() const noexcept override { return before_ != after_; }
private:
    EditorCommandResult apply(EditorCommandContext& context, std::uint8_t layer) const;
    EditorCommandMetadata metadata_;
    GameObjectId game_object_id_;
    std::uint8_t before_ = 0;
    std::uint8_t after_ = 0;
};

} // namespace sentwin::editor
