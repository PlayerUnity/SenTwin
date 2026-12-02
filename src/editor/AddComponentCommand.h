#pragma once

#include "IEditorCommand.h"
#include "../scene/ComponentSnapshot.h"
#include "../scene/GameObjectId.h"

#include <optional>

namespace sentwin::editor {

class IAddComponentCommandTargetResolver :
    public virtual IEditorCommandTargetResolver {
public:
    virtual EditorCommandResult add_component_for_command(
        const GameObjectId& object_id,
        ComponentType component_type,
        sentwin::scene::ComponentSnapshot& created_snapshot) = 0;
    virtual EditorCommandResult remove_component_for_command(
        const GameObjectId& object_id,
        ComponentType component_type) = 0;
    virtual EditorCommandResult restore_component_for_command(
        const GameObjectId& object_id,
        const sentwin::scene::ComponentSnapshot& snapshot) = 0;
};

class AddComponentCommand final : public IEditorCommand {
public:
    AddComponentCommand(
        std::string project_uuid,
        std::string scene_identity,
        std::uint64_t scene_generation,
        GameObjectId object_id,
        ComponentType component_type,
        std::optional<sentwin::scene::ComponentSnapshot> initial_snapshot = {},
        EditorCommandClock::time_point timestamp = EditorCommandClock::now());

    const EditorCommandMetadata& metadata() const noexcept override {
        return metadata_;
    }
    std::string diagnostic_target_id() const override {
        return object_id_.value();
    }
    EditorCommandResult execute(EditorCommandContext& context) override;
    EditorCommandResult undo(EditorCommandContext& context) override;
    EditorCommandResult redo(EditorCommandContext& context) override;
    std::size_t estimated_memory_bytes() const noexcept override;
    std::size_t estimated_snapshot_bytes() const noexcept override {
        return estimated_memory_bytes();
    }

    const std::optional<sentwin::scene::ComponentSnapshot>& snapshot() const {
        return snapshot_;
    }

private:
    EditorCommandResult validate_scope(
        const EditorCommandContext& context) const;
    IAddComponentCommandTargetResolver* resolver(
        EditorCommandContext& context) const;

    EditorCommandMetadata metadata_;
    std::string project_uuid_;
    std::uint64_t scene_generation_ = 0;
    GameObjectId object_id_;
    ComponentType component_type_ = ComponentType::Unknown;
    std::optional<sentwin::scene::ComponentSnapshot> initial_snapshot_;
    std::optional<sentwin::scene::ComponentSnapshot> snapshot_;
};

} // namespace sentwin::editor
