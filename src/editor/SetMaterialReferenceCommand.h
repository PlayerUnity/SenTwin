#pragma once

#include "IEditorCommand.h"
#include "../scene/AssetReference.h"

namespace sentwin::editor {

class ISetMaterialReferenceCommandTargetResolver :
    public virtual IEditorCommandTargetResolver {
public:
    virtual EditorCommandResult validate_material_reference(
        const GameObjectId& object_id,
        const sentwin::scene::AssetReferenceSlot& slot,
        const sentwin::scene::AssetReferenceValue& value) const = 0;
    virtual EditorCommandResult write_material_reference(
        const GameObjectId& object_id,
        const sentwin::scene::AssetReferenceSlot& slot,
        const sentwin::scene::AssetReferenceValue& value) = 0;
};

class SetMaterialReferenceCommand final : public IEditorCommand {
public:
    SetMaterialReferenceCommand(
        std::string project_uuid, std::string scene_id,
        std::uint64_t scene_generation, GameObjectId game_object_id,
        sentwin::scene::AssetReferenceSlot material_slot,
        sentwin::scene::AssetReferenceValue before,
        sentwin::scene::AssetReferenceValue after);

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
        const sentwin::scene::AssetReferenceValue& value, bool restore_previous = false) const;
    EditorCommandResult validate_scope(
        const EditorCommandContext& context) const;

    EditorCommandMetadata metadata_;
    std::string project_uuid_;
    std::uint64_t scene_generation_ = 0;
    GameObjectId game_object_id_;
    sentwin::scene::AssetReferenceSlot material_slot_;
    sentwin::scene::AssetReferenceValue before_;
    sentwin::scene::AssetReferenceValue after_;
};

} // namespace sentwin::editor
