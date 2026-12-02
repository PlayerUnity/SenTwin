#pragma once

#include "IEditorCommand.h"
#include "../scene/GameObjectHierarchyLocation.h"
#include "../scene/Transform.h"

#include <optional>

namespace sentwin::editor {

struct ReparentGameObjectTransformState {
    std::optional<Transform> local;
    glm::mat4 world{1.0f};
    uint64_t local_generation = 0;
    uint64_t world_generation = 0;
};

class IReparentGameObjectCommandTargetResolver :
    public virtual IEditorCommandTargetResolver {
public:
    virtual std::optional<sentwin::scene::GameObjectHierarchyLocation>
        query_reparent_location(const GameObjectId& id) const = 0;
    virtual std::optional<ReparentGameObjectTransformState>
        query_reparent_transform(const GameObjectId& id) const = 0;
    virtual std::optional<sentwin::scene::GameObjectReparentPlan>
        can_reparent_game_object(
            const sentwin::scene::GameObjectReparentRequest& request) = 0;
    virtual EditorCommandResult reparent_game_object_for_command(
        const sentwin::scene::GameObjectReparentRequest& request) = 0;
    virtual EditorCommandResult restore_reparent_state_for_command(
        const GameObjectId& id,
        const sentwin::scene::GameObjectHierarchyLocation& location,
        const std::optional<Transform>& local_transform) = 0;
    virtual void trace_reparent_command(
        const char* phase,
        const GameObjectId& object_id,
        const sentwin::scene::GameObjectHierarchyLocation& before,
        const sentwin::scene::GameObjectHierarchyLocation& after,
        bool keep_world_transform,
        double elapsed_milliseconds) const {}
};

class ReparentGameObjectCommand final : public IEditorCommand {
public:
    ReparentGameObjectCommand(
        std::string project_uuid,
        std::string scene_id,
        uint64_t scene_generation,
        sentwin::scene::GameObjectReparentRequest request,
        EditorCommandClock::time_point timestamp = EditorCommandClock::now());

    const EditorCommandMetadata& metadata() const noexcept override {
        return metadata_;
    }
    std::string diagnostic_target_id() const override {
        return request_.object_id.value();
    }
    EditorCommandResult execute(EditorCommandContext& context) override;
    EditorCommandResult undo(EditorCommandContext& context) override;
    EditorCommandResult redo(EditorCommandContext& context) override;
    std::size_t estimated_memory_bytes() const noexcept override;

private:
    EditorCommandResult validate_scope(
        const EditorCommandContext& context) const;
    IReparentGameObjectCommandTargetResolver* resolver(
        EditorCommandContext& context) const;
    EditorCommandResult restore(
        EditorCommandContext& context,
        const sentwin::scene::GameObjectHierarchyLocation& location,
        const std::optional<Transform>& local_transform);

    EditorCommandMetadata metadata_;
    std::string project_uuid_;
    uint64_t scene_generation_ = 0;
    sentwin::scene::GameObjectReparentRequest request_;
    std::optional<sentwin::scene::GameObjectHierarchyLocation> before_location_;
    std::optional<sentwin::scene::GameObjectHierarchyLocation> after_location_;
    std::optional<Transform> before_local_;
    std::optional<Transform> after_local_;
    glm::mat4 before_world_{1.0f};
    glm::mat4 after_world_{1.0f};
    uint64_t before_local_generation_ = 0;
    uint64_t before_world_generation_ = 0;
    uint64_t after_local_generation_ = 0;
    uint64_t after_world_generation_ = 0;
};

} // namespace sentwin::editor
