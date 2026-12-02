#pragma once
#include "IEditorCommand.h"
#include "../scene/AssetReference.h"

namespace sentwin::editor {
class ISetModelReferenceCommandTargetResolver : public virtual IEditorCommandTargetResolver {
public:
    virtual EditorCommandResult validate_model_reference(
        const GameObjectId&, const sentwin::scene::AssetReferenceSlot&,
        const sentwin::scene::AssetReferenceValue&) const = 0;
    virtual EditorCommandResult switch_model_reference(
        const GameObjectId&, const sentwin::scene::AssetReferenceSlot&,
        const sentwin::scene::AssetReferenceValue&, std::uint64_t*) = 0;
};

class SetModelReferenceCommand final : public IEditorCommand {
public:
    SetModelReferenceCommand(std::string project_uuid, std::string scene_id,
        std::uint64_t scene_generation, GameObjectId game_object_id,
        sentwin::scene::AssetReferenceSlot model_slot,
        sentwin::scene::AssetReferenceValue before,
        sentwin::scene::AssetReferenceValue after);
    const EditorCommandMetadata& metadata() const noexcept override { return metadata_; }
    EditorCommandResult execute(EditorCommandContext&) override;
    EditorCommandResult undo(EditorCommandContext&) override;
    EditorCommandResult redo(EditorCommandContext&) override;
    bool has_effect() const noexcept override { return before_ != after_; }
    std::size_t estimated_memory_bytes() const noexcept override;
    std::uint64_t request_generation() const noexcept { return request_generation_; }
private:
    EditorCommandResult apply(EditorCommandContext&, const sentwin::scene::AssetReferenceValue&);
    EditorCommandResult validate_scope(const EditorCommandContext&) const;
    EditorCommandMetadata metadata_;
    std::string project_uuid_;
    std::uint64_t scene_generation_ = 0;
    GameObjectId game_object_id_;
    sentwin::scene::AssetReferenceSlot model_slot_;
    sentwin::scene::AssetReferenceValue before_;
    sentwin::scene::AssetReferenceValue after_;
    std::uint64_t request_generation_ = 0;
};
} // namespace sentwin::editor
