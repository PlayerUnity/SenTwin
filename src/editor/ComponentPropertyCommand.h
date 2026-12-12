#pragma once

#include "IEditorCommand.h"
#include "../scene/ComponentProperty.h"
#include "../scene/ComponentSnapshot.h"
#include "../scene/GameObjectId.h"

namespace sentwin::editor {

class IComponentPropertyCommandTargetResolver :
    public virtual IEditorCommandTargetResolver {
public:
    virtual EditorCommandResult validate_component_property(
        const GameObjectId& object_id,
        ComponentType component_type,
        sentwin::scene::ComponentPropertyId property_id,
        const sentwin::scene::ComponentPropertyValue& value) const = 0;
    virtual EditorCommandResult write_component_property(
        const GameObjectId& object_id,
        ComponentType component_type,
        sentwin::scene::ComponentPropertyId property_id,
        const sentwin::scene::ComponentPropertyValue& value) = 0;
    virtual EditorCommandResult write_component_property_exact(
        const GameObjectId&, ComponentType, sentwin::scene::ComponentPropertyId,
        const sentwin::scene::ComponentPropertyValue&) {
        return EditorCommandResult::failed("Exact component property writes are unsupported by this resolver",
            EditorCommandError::InvalidProperty);
    }
    virtual EditorCommandResult validate_script_component_snapshot(
        const GameObjectId&,
        const sentwin::scene::ScriptSnapshot&) const {
        return EditorCommandResult::failed(
            "Script component snapshots are unsupported by this resolver",
            EditorCommandError::InternalError);
    }
    virtual EditorCommandResult write_script_component_snapshot(
        const GameObjectId&,
        const sentwin::scene::ScriptSnapshot&) {
        return EditorCommandResult::failed(
            "Script component snapshots are unsupported by this resolver",
            EditorCommandError::InternalError);
    }
};

class ComponentPropertyCommand final : public IEditorCommand {
public:
    enum class Comparison { Default, Exact };
    ComponentPropertyCommand(
        std::string project_uuid,
        std::string scene_id,
        std::uint64_t scene_generation,
        GameObjectId game_object_id,
        ComponentType component_type,
        sentwin::scene::ComponentPropertyId property_id,
        sentwin::scene::ComponentPropertyValue before,
        sentwin::scene::ComponentPropertyValue after,
        std::string merge_key = {},
        EditorCommandClock::time_point timestamp = EditorCommandClock::now(),
        Comparison comparison = Comparison::Default);
    ComponentPropertyCommand(
        std::string project_uuid,
        std::string scene_id,
        std::uint64_t scene_generation,
        GameObjectId game_object_id,
        std::string script_property_id,
        sentwin::scene::ScriptSnapshot before,
        sentwin::scene::ScriptSnapshot after,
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

    const sentwin::scene::ComponentPropertyValue& before() const noexcept {
        return before_;
    }
    const sentwin::scene::ComponentPropertyValue& after() const noexcept {
        return after_;
    }
    const sentwin::scene::ScriptSnapshot* script_before() const noexcept {
        return script_mode_ ? &script_before_ : nullptr;
    }
    const sentwin::scene::ScriptSnapshot* script_after() const noexcept {
        return script_mode_ ? &script_after_ : nullptr;
    }

private:
    EditorCommandResult validate_scope(
        const EditorCommandContext& context) const;
    EditorCommandResult validate_and_apply(
        EditorCommandContext& context,
        const sentwin::scene::ComponentPropertyValue& value) const;
    EditorCommandResult write_value(IComponentPropertyCommandTargetResolver& target,
        const sentwin::scene::ComponentPropertyValue& value) const;
    IComponentPropertyCommandTargetResolver* resolver(
        EditorCommandContext& context) const;

    EditorCommandMetadata metadata_;
    std::string project_uuid_;
    std::uint64_t scene_generation_ = 0;
    GameObjectId game_object_id_;
    ComponentType component_type_ = ComponentType::Unknown;
    sentwin::scene::ComponentPropertyId property_id_;
    sentwin::scene::ComponentPropertyValue before_;
    sentwin::scene::ComponentPropertyValue after_;
    Comparison comparison_ = Comparison::Default;
    bool script_mode_ = false;
    std::string script_property_id_;
    sentwin::scene::ScriptSnapshot script_before_;
    sentwin::scene::ScriptSnapshot script_after_;
};

// One gesture/history entry for the two persistent Rect properties. Each
// child uses the existing property validation, Scene notification and scope.
class UIRectResizeCommand final : public IEditorCommand {
public:
    UIRectResizeCommand(const EditorCommandContext& context, GameObjectId id,
        glm::vec2 before_position, glm::vec2 before_size,
        glm::vec2 after_position, glm::vec2 after_size, std::string key)
        : id_(std::move(id)), scope_(context.command_scope()),
          position_(context.project_id, context.scene_id, context.scene_generation, id_, ComponentType::UIRect,
            sentwin::scene::ComponentPropertyId::UIRectAnchoredPosition, before_position, after_position, key),
          size_(context.project_id, context.scene_id, context.scene_generation, id_, ComponentType::UIRect,
            sentwin::scene::ComponentPropertyId::UIRectSizeDelta, before_size, after_size, key) {
        metadata_ = position_.metadata(); metadata_.name = "Resize UI Rect";
    }
    const EditorCommandMetadata& metadata() const noexcept override { return metadata_; }
    std::string diagnostic_target_id() const override { return id_.value(); }
    bool has_effect() const noexcept override { return position_.has_effect() || size_.has_effect(); }
    std::size_t estimated_memory_bytes() const noexcept override { return sizeof(*this); }
    EditorCommandResult execute(EditorCommandContext& c) override {
        auto result = position_.execute(c); if (!result.success) return result;
        result = size_.execute(c);
        if (!result.success) { const auto rollback = position_.undo(c); if (!rollback.success) return rollback; }
        return result;
    }
    EditorCommandResult undo(EditorCommandContext& c) override {
        auto result = size_.undo(c); if (!result.success) return result;
        result = position_.undo(c);
        if (!result.success) { const auto rollback = size_.redo(c); if (!rollback.success) return rollback; }
        return result;
    }
    EditorCommandResult redo(EditorCommandContext& c) override { return execute(c); }
    bool try_merge(const IEditorCommand& other) override {
        const auto* next = dynamic_cast<const UIRectResizeCommand*>(&other);
        if (!next || id_ != next->id_ || scope_ != next->scope_ || metadata_.merge_key != next->metadata_.merge_key) return false;
        return position_.try_merge(next->position_) && size_.try_merge(next->size_);
    }
private:
    GameObjectId id_;
    EditorCommandScope scope_;
    ComponentPropertyCommand position_, size_;
    EditorCommandMetadata metadata_;
};

} // namespace sentwin::editor
