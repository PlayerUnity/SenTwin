#pragma once

#include "IEditorCommand.h"
#include "../scene/GameObjectSubtreeSnapshot.h"

#include <optional>

namespace sentwin::editor {

struct DeleteGameObjectSelectionSnapshot {
    std::vector<GameObjectId> selected_ids;
    GameObjectId primary_id;
    std::optional<GameObjectId> model_node_object_id;
    uint32_t model_node_index = 0;
};

// Transient gateway to the active Scene. Implementations must delegate these
// operations to capture_subtree(), restore_subtree(), and Scene's subtree
// removal API; the command never owns or retains this resolver.
class IDeleteGameObjectCommandTargetResolver :
    public virtual IEditorCommandTargetResolver {
public:
    virtual std::optional<sentwin::scene::GameObjectSubtreeSnapshot>
        capture_delete_subtree(
            const GameObjectId& root_id, std::string* error) const = 0;
    virtual EditorCommandResult delete_scene_subtree(
        const GameObjectId& root_id) = 0;
    virtual EditorCommandResult restore_delete_subtree(
        const sentwin::scene::GameObjectSubtreeSnapshot& snapshot,
        const GameObjectId& parent_id,
        std::size_t sibling_index) = 0;
    virtual bool scene_game_object_exists(const GameObjectId& id) const = 0;
    virtual DeleteGameObjectSelectionSnapshot capture_delete_selection()
        const = 0;
    virtual void apply_delete_selection(
        const DeleteGameObjectSelectionSnapshot& selection,
        bool restore) = 0;
    virtual void mark_delete_scene_modified() = 0;
    virtual void trace_delete_command(
        const char* phase,
        const GameObjectId& target_id,
        std::size_t snapshot_bytes,
        std::size_t subtree_objects,
        double elapsed_milliseconds) const {}
};

class DeleteGameObjectCommand final : public IEditorCommand {
public:
    DeleteGameObjectCommand(
        std::string scene_id,
        GameObjectId target_id,
        EditorCommandClock::time_point timestamp = EditorCommandClock::now());

    const EditorCommandMetadata& metadata() const noexcept override {
        return metadata_;
    }
    std::string diagnostic_target_id() const override {
        return target_id_.value();
    }
    EditorCommandResult execute(EditorCommandContext& context) override;
    EditorCommandResult undo(EditorCommandContext& context) override;
    EditorCommandResult redo(EditorCommandContext& context) override;
    std::size_t estimated_memory_bytes() const noexcept override;

    const std::optional<sentwin::scene::GameObjectSubtreeSnapshot>& snapshot()
        const noexcept { return snapshot_; }

private:
    IDeleteGameObjectCommandTargetResolver* resolver(
        EditorCommandContext& context) const;
    EditorCommandResult remove(EditorCommandContext& context, bool capture);

    EditorCommandMetadata metadata_;
    GameObjectId target_id_;
    std::optional<sentwin::scene::GameObjectSubtreeSnapshot> snapshot_;
    std::optional<DeleteGameObjectSelectionSnapshot> selection_;
};

} // namespace sentwin::editor
