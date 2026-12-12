#pragma once

#include "IEditorCommand.h"
#include "../scene/PrefabInstantiationService.h"

namespace sentwin::editor {

class IInstantiatePrefabCommandTargetResolver : public virtual IEditorCommandTargetResolver {
public:
    virtual EditorCommandResult restore_prefab_instance(
        const sentwin::scene::PreparedPrefabInstance& instance) = 0;
    virtual EditorCommandResult remove_prefab_instance(const GameObjectId& root_id) = 0;
    virtual bool prefab_game_object_exists(const GameObjectId& id) const = 0;
    virtual void select_prefab_instance(const GameObjectId& root_id) = 0;
};

class InstantiatePrefabCommand final : public IEditorCommand {
public:
    InstantiatePrefabCommand(EditorCommandScope scope,
        sentwin::scene::PreparedPrefabInstance instance);
    const EditorCommandMetadata& metadata() const noexcept override { return metadata_; }
    std::string diagnostic_target_id() const override { return instance_.identity.prefab_asset_uuid.uuid; }
    EditorCommandResult execute(EditorCommandContext&) override;
    EditorCommandResult undo(EditorCommandContext&) override;
    EditorCommandResult redo(EditorCommandContext&) override;
    std::size_t estimated_memory_bytes() const noexcept override;
    bool requires_reserved_history() const noexcept override {
        return !instance_.source_prefab.nested_models.empty() ||
            sentwin::scene::model_prefab_binding(instance_.source_prefab) != nullptr;
    }
private:
    EditorCommandResult restore(EditorCommandContext&);
    IInstantiatePrefabCommandTargetResolver* resolver(EditorCommandContext&) const;
    EditorCommandScope scope_;
    sentwin::scene::PreparedPrefabInstance instance_;
    EditorCommandMetadata metadata_;
    bool executed_ = false;
};
} // namespace sentwin::editor
