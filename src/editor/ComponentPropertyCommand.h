#pragma once

#include "IEditorCommand.h"
#include "../scene/ComponentProperty.h"
#include "../scene/GameObjectId.h"

namespace nexus::editor {

class IComponentPropertyCommandTargetResolver :
    public virtual IEditorCommandTargetResolver {
public:
    virtual EditorCommandResult validate_component_property(
        const GameObjectId& object_id,
        ComponentType component_type,
        nexus::scene::ComponentPropertyId property_id,
        const nexus::scene::ComponentPropertyValue& value) const = 0;
    virtual EditorCommandResult write_component_property(
        const GameObjectId& object_id,
        ComponentType component_type,
        nexus::scene::ComponentPropertyId property_id,
        const nexus::scene::ComponentPropertyValue& value) = 0;
};

class ComponentPropertyCommand final : public IEditorCommand {
public:
    ComponentPropertyCommand(
        std::string project_uuid,
        std::string scene_id,
        std::uint64_t scene_generation,
        GameObjectId game_object_id,
        ComponentType component_type,
        nexus::scene::ComponentPropertyId property_id,
        nexus::scene::ComponentPropertyValue before,
        nexus::scene::ComponentPropertyValue after,
        std::string merge_key = {},
        EditorCommandClock::time_point timestamp = EditorCommandClock::now());

    const EditorCommandMetadata& metadata() const noexcept override {
        return metadata_;
    }
    EditorCommandResult execute(EditorCommandContext& context) override;
    EditorCommandResult undo(EditorCommandContext& context) override;
    EditorCommandResult redo(EditorCommandContext& context) override;
    bool try_merge(const IEditorCommand& newer) override;
    bool allows_automatic_merge() const noexcept override;
    std::optional<EditorCommandMergeIdentity> merge_identity() const override;
    bool has_effect() const noexcept override;
    std::size_t estimated_memory_bytes() const noexcept override;

    const nexus::scene::ComponentPropertyValue& before() const noexcept {
        return before_;
    }
    const nexus::scene::ComponentPropertyValue& after() const noexcept {
        return after_;
    }

private:
    EditorCommandResult validate_scope(
        const EditorCommandContext& context) const;
    EditorCommandResult validate_and_apply(
        EditorCommandContext& context,
        const nexus::scene::ComponentPropertyValue& value) const;
    IComponentPropertyCommandTargetResolver* resolver(
        EditorCommandContext& context) const;

    EditorCommandMetadata metadata_;
    std::string project_uuid_;
    std::uint64_t scene_generation_ = 0;
    GameObjectId game_object_id_;
    ComponentType component_type_ = ComponentType::Unknown;
    nexus::scene::ComponentPropertyId property_id_;
    nexus::scene::ComponentPropertyValue before_;
    nexus::scene::ComponentPropertyValue after_;
};

} // namespace nexus::editor
