#pragma once

#include "IEditorCommand.h"
#include "../scene/GameObjectSubtreeSnapshot.h"

#include <optional>

namespace sentwin::editor {

struct DuplicateGameObjectSelectionSnapshot {
    std::vector<GameObjectId> selected_ids;
    GameObjectId primary_id;
    std::optional<GameObjectId> model_node_object_id;
    uint32_t model_node_index = 0;
};

class IDuplicateGameObjectCommandTargetResolver :
    public virtual IEditorCommandTargetResolver {
public:
    virtual std::optional<sentwin::scene::GameObjectSubtreeSnapshot>
        capture_duplicate_source(
            const GameObjectId& source_id, std::string* error) const = 0;
    virtual std::optional<sentwin::scene::ClonedGameObjectSubtreeSnapshot>
        clone_duplicate_source(
            const sentwin::scene::GameObjectSubtreeSnapshot& source,
            std::string* error) const = 0;
    virtual EditorCommandResult restore_duplicate_subtree(
        const sentwin::scene::GameObjectSubtreeSnapshot& snapshot,
        const GameObjectId& parent_id,
        std::size_t sibling_index) = 0;
    virtual EditorCommandResult delete_duplicate_subtree(
        const GameObjectId& duplicate_root_id) = 0;
    virtual bool duplicate_game_object_exists(
        const GameObjectId& id) const = 0;
    virtual DuplicateGameObjectSelectionSnapshot
        capture_duplicate_selection() const = 0;
    virtual void apply_duplicate_selection(
        const DuplicateGameObjectSelectionSnapshot& previous_selection,
        const GameObjectId& duplicate_root_id,
        bool restore_previous) = 0;
    virtual void mark_duplicate_scene_modified() = 0;
    virtual void trace_duplicate_command(
        const char* phase,
        const GameObjectId& duplicate_root_id,
        std::size_t snapshot_bytes,
        std::size_t subtree_objects,
        std::size_t resource_references,
        double elapsed_milliseconds) const {}
};

class DuplicateGameObjectCommand final : public IEditorCommand {
public:
    DuplicateGameObjectCommand(
        std::string project_id,
        std::string scene_id,
        GameObjectId source_id,
        EditorCommandClock::time_point timestamp = EditorCommandClock::now());
    DuplicateGameObjectCommand(
        std::string project_id,
        std::string scene_id,
        sentwin::scene::GameObjectSubtreeSnapshot clipboard_source,
        GameObjectId target_parent_id,
        std::size_t target_sibling_index);

    const EditorCommandMetadata& metadata() const noexcept override {
        return metadata_;
    }
    std::string diagnostic_target_id() const override {
        return source_id_.value();
    }
    EditorCommandResult execute(EditorCommandContext& context) override;
    EditorCommandResult undo(EditorCommandContext& context) override;
    EditorCommandResult redo(EditorCommandContext& context) override;
    std::size_t estimated_memory_bytes() const noexcept override;

    const GameObjectId& source_id() const noexcept { return source_id_; }
    const GameObjectId& duplicate_root_id() const noexcept {
        return duplicate_root_id_;
    }
    const sentwin::scene::GameObjectIdRemap& source_to_duplicate() const noexcept {
        return source_to_duplicate_;
    }
    const std::optional<sentwin::scene::GameObjectSubtreeSnapshot>& snapshot()
        const noexcept { return duplicate_snapshot_; }

private:
    EditorCommandResult validate_scope(
        const EditorCommandContext& context) const;
    IDuplicateGameObjectCommandTargetResolver* resolver(
        EditorCommandContext& context) const;
    EditorCommandResult restore_saved_copy(EditorCommandContext& context);

    EditorCommandMetadata metadata_;
    std::string project_id_;
    GameObjectId source_id_;
    GameObjectId duplicate_root_id_;
    sentwin::scene::GameObjectIdRemap source_to_duplicate_;
    std::optional<sentwin::scene::GameObjectSubtreeSnapshot>
        duplicate_snapshot_;
    std::optional<sentwin::scene::GameObjectSubtreeSnapshot>
        clipboard_source_;
    GameObjectId target_parent_id_;
    std::size_t target_sibling_index_ = 0;
    std::optional<DuplicateGameObjectSelectionSnapshot> selection_;
};

} // namespace sentwin::editor
