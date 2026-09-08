#pragma once

#include "IEditorCommand.h"
#include "../scene/AssetReference.h"

namespace nexus::editor {

class ISetMeshReferenceCommandTargetResolver :
    public virtual IEditorCommandTargetResolver {
public:
    virtual EditorCommandResult validate_mesh_reference(
        const GameObjectId& object_id,
        const nexus::scene::AssetReferenceSlot& slot,
        const nexus::scene::AssetReferenceValue& value) const = 0;
    virtual EditorCommandResult write_mesh_reference(
        const GameObjectId& object_id,
        const nexus::scene::AssetReferenceSlot& slot,
        const nexus::scene::AssetReferenceValue& value) = 0;
};

class SetMeshReferenceCommand final : public IEditorCommand {
public:
    SetMeshReferenceCommand(
        std::string project_uuid, std::string scene_id,
        std::uint64_t scene_generation, GameObjectId game_object_id,
        nexus::scene::AssetReferenceSlot mesh_slot,
        nexus::scene::AssetReferenceValue before,
        nexus::scene::AssetReferenceValue after);

    const EditorCommandMetadata& metadata() const noexcept override {
        return metadata_;
    }
    EditorCommandResult execute(EditorCommandContext& context) override;
    EditorCommandResult undo(EditorCommandContext& context) override;
    EditorCommandResult redo(EditorCommandContext& context) override;
    bool has_effect() const noexcept override { return before_ != after_; }
    std::size_t estimated_memory_bytes() const noexcept override;

private:
    EditorCommandResult apply(
        EditorCommandContext& context,
        const nexus::scene::AssetReferenceValue& value) const;
    EditorCommandResult validate_scope(
        const EditorCommandContext& context) const;

    EditorCommandMetadata metadata_;
    std::string project_uuid_;
    std::uint64_t scene_generation_ = 0;
    GameObjectId game_object_id_;
    nexus::scene::AssetReferenceSlot mesh_slot_;
    nexus::scene::AssetReferenceValue before_;
    nexus::scene::AssetReferenceValue after_;
};

} // namespace nexus::editor
