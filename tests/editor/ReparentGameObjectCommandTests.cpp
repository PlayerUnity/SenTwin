#include "../../src/editor/EditorCommandStack.h"
#include "../../src/editor/ReparentGameObjectCommand.h"
#include "../../src/editor/HierarchyReparentDropPolicy.h"
#include "../../src/scene/GameObjectContainer.h"
#include "../../src/scene/TransformComponent.h"

#include <cmath>
#include <iostream>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << "FAILED: " << message << '\n';
    return condition;
}

bool near(const glm::mat4& left, const glm::mat4& right) {
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row)
            if (std::abs(left[column][row] - right[column][row]) > 0.001f)
                return false;
    return true;
}

class Resolver final :
    public nexus::editor::IReparentGameObjectCommandTargetResolver {
public:
    std::optional<nexus::scene::GameObjectHierarchyLocation>
    query_reparent_location(const GameObjectId& id) const override {
        return objects.location_of(id);
    }

    std::optional<nexus::editor::ReparentGameObjectTransformState>
    query_reparent_transform(const GameObjectId& id) const override {
        const GameObject* object = objects.find(id);
        if (object == nullptr) return std::nullopt;
        nexus::editor::ReparentGameObjectTransformState result;
        if (const auto* transform = object->component<TransformComponent>()) {
            result.local = transform->local_transform();
            result.world = transform->world_transform();
            result.local_generation = transform->local_generation();
            result.world_generation = transform->world_generation();
        }
        return result;
    }

    std::optional<nexus::scene::GameObjectReparentPlan>
    can_reparent_game_object(
        const nexus::scene::GameObjectReparentRequest& request) override {
        return objects.can_reparent(request);
    }

    nexus::editor::EditorCommandResult reparent_game_object_for_command(
        const nexus::scene::GameObjectReparentRequest& request) override {
        return objects.apply_reparent(request)
            ? nexus::editor::EditorCommandResult::ok()
            : nexus::editor::EditorCommandResult::failed(
                "Reparent failed", nexus::editor::EditorCommandError::TargetMissing);
    }

    nexus::editor::EditorCommandResult restore_reparent_state_for_command(
        const GameObjectId& id,
        const nexus::scene::GameObjectHierarchyLocation& location,
        const std::optional<Transform>& local_transform) override {
        GameObject* object = objects.find(id);
        if (object == nullptr ||
            (location.parent_id.valid() &&
             objects.find(location.parent_id) == nullptr)) {
            return nexus::editor::EditorCommandResult::failed(
                "Object or Parent is missing",
                nexus::editor::EditorCommandError::TargetMissing);
        }
        if (!objects.apply_reparent(
                {id, location.parent_id, location.sibling_index, false})) {
            return nexus::editor::EditorCommandResult::failed("Restore failed");
        }
        if (local_transform) {
            auto* transform = object->component<TransformComponent>();
            if (transform == nullptr)
                return nexus::editor::EditorCommandResult::failed(
                    "Transform is missing",
                    nexus::editor::EditorCommandError::ComponentMissing);
            transform->local_transform() = *local_transform;
            objects.update_world_transforms();
        }
        return nexus::editor::EditorCommandResult::ok();
    }

    GameObjectContainer objects;
};

std::unique_ptr<nexus::editor::ReparentGameObjectCommand> command(
    const GameObjectId& object, const GameObjectId& parent,
    std::size_t index, bool keep_world,
    const char* project = "project", const char* scene = "scene",
    uint64_t generation = 7) {
    return std::make_unique<nexus::editor::ReparentGameObjectCommand>(
        project, scene, generation,
        nexus::scene::GameObjectReparentRequest{
            object, parent, index, keep_world});
}

} // namespace

int main() {
    using namespace nexus::editor;
    bool passed = true;
    using nexus::editor::HierarchyReparentDropZone;
    const nexus::scene::GameObjectHierarchyLocation dragged_location{
        GameObjectId::from_string("parent"), 0};
    const nexus::scene::GameObjectHierarchyLocation target_location{
        GameObjectId::from_string("parent"), 2};
    const GameObjectId dragged_id = GameObjectId::from_string("dragged");
    const GameObjectId target_id = GameObjectId::from_string("target");
    const auto above = nexus::editor::make_hierarchy_reparent_request(
        dragged_id, dragged_location, target_id, target_location,
        3, 0, HierarchyReparentDropZone::Above);
    const auto below = nexus::editor::make_hierarchy_reparent_request(
        dragged_id, dragged_location, target_id, target_location,
        3, 0, HierarchyReparentDropZone::Below);
    const auto onto = nexus::editor::make_hierarchy_reparent_request(
        dragged_id, dragged_location, target_id, target_location,
        3, 0, HierarchyReparentDropZone::Onto);
    const auto blank = nexus::editor::make_hierarchy_reparent_request(
        dragged_id, dragged_location, {}, {}, 0, 5,
        HierarchyReparentDropZone::RootEnd);
    passed &= require(
        above && above->target_parent_id == target_location.parent_id &&
            above->target_sibling_index == 1 && below &&
            below->target_sibling_index == 2 && onto &&
            onto->target_parent_id == target_id &&
            onto->target_sibling_index == 3 && blank &&
            !blank->target_parent_id.valid() &&
            blank->target_sibling_index == 5 &&
            above->keep_world_transform,
        "Hierarchy drop zones did not produce normalized Keep World requests");
    passed &= require(
        !nexus::editor::make_hierarchy_reparent_request(
            {}, dragged_location, target_id, target_location, 0, 0,
            HierarchyReparentDropZone::Onto),
        "Cancelled/invalid drag produced a reparent request");

    Resolver resolver;
    GameObject& parent_a = resolver.objects.create("Parent A");
    GameObject& parent_b = resolver.objects.create("Parent B");
    GameObject& child = resolver.objects.create("Child");
    GameObject& grandchild = resolver.objects.create("Grandchild");
    GameObject& unrelated = resolver.objects.create("Unrelated");
    auto* a_transform = parent_a.add_component<TransformComponent>();
    auto* b_transform = parent_b.add_component<TransformComponent>();
    auto* child_transform = child.add_component<TransformComponent>();
    auto* grandchild_transform =
        grandchild.add_component<TransformComponent>();
    auto* unrelated_transform =
        unrelated.add_component<TransformComponent>();
    a_transform->local_position() = glm::vec3(10, 0, 0);
    b_transform->local_position() = glm::vec3(-4, 3, 0);
    child_transform->local_position() = glm::vec3(1, 2, 3);
    resolver.objects.set_parent_at(child.id(), parent_a.id(), 0);
    resolver.objects.set_parent_at(grandchild.id(), child.id(), 0);
    resolver.objects.update_world_transforms();
    const GameObjectId stable_id = child.id();
    const glm::mat4 initial_world = child_transform->world_transform();
    const Transform initial_local = child_transform->local_transform();

    EditorCommandContext context{"project", "scene", 7, &resolver};
    EditorCommandStack stack(32);
    stack.set_scope("project", "scene");
    passed &= require(stack.execute(
        command(child.id(), parent_b.id(), 0, true), context).success,
        "Cross-parent Keep World execute failed");
    const Transform keep_world_after = child_transform->local_transform();
    passed &= require(child.parent_id() == parent_b.id() &&
        near(child_transform->world_transform(), initial_world),
        "Keep World execute changed World Transform");
    for (int iteration = 0; iteration < 3; ++iteration) {
        passed &= require(stack.undo(context).success &&
            child.parent_id() == parent_a.id() && child.id() == stable_id &&
            near(child_transform->local_transform().matrix(), initial_local.matrix()) &&
            near(child_transform->world_transform(), initial_world),
            "Keep World undo did not restore saved state");
        passed &= require(stack.redo(context).success &&
            child.parent_id() == parent_b.id() && child.id() == stable_id &&
            near(child_transform->local_transform().matrix(),
                 keep_world_after.matrix()) &&
            near(child_transform->world_transform(), initial_world),
            "Keep World redo re-derived a different result");
    }

    // Keep Local must restore the exact local values on every transition.
    EditorCommandStack local_stack(8);
    local_stack.set_scope("project", "scene");
    const Transform local_before = child_transform->local_transform();
    const uint64_t child_world_generation_before_local =
        child_transform->world_generation();
    const uint64_t grandchild_world_generation_before_local =
        grandchild_transform->world_generation();
    const uint64_t unrelated_world_generation =
        unrelated_transform->world_generation();
    passed &= require(local_stack.execute(
        command(child.id(), {}, 2, false), context).success,
        "Move-to-root Keep Local failed");
    const glm::mat4 root_world = child_transform->world_transform();
    passed &= require(
        child_transform->world_generation() >
            child_world_generation_before_local &&
            grandchild_transform->world_generation() >
                grandchild_world_generation_before_local &&
            unrelated_transform->world_generation() ==
                unrelated_world_generation,
        "Reparent did not isolate Transform generations to the moved subtree");
    for (int iteration = 0; iteration < 2; ++iteration) {
        passed &= require(local_stack.undo(context).success &&
            child.parent_id() == parent_b.id() &&
            near(child_transform->local_transform().matrix(), local_before.matrix()),
            "Keep Local undo changed Local Transform");
        passed &= require(local_stack.redo(context).success &&
            !child.parent_id().valid() &&
            near(child_transform->local_transform().matrix(), local_before.matrix()) &&
            near(child_transform->world_transform(), root_world),
            "Keep Local redo changed its saved result");
    }

    // Same-parent ordering uses saved locations in both directions.
    GameObject& sibling = resolver.objects.create("Sibling");
    sibling.add_component<TransformComponent>();
    resolver.objects.set_parent_at(child.id(), parent_a.id(), 0);
    resolver.objects.set_parent_at(sibling.id(), parent_a.id(), 1);
    EditorCommandStack order_stack(8);
    order_stack.set_scope("project", "scene");
    passed &= require(order_stack.execute(
        command(child.id(), parent_a.id(), 1, false), context).success &&
        parent_a.children()[1] == child.id() && order_stack.undo(context).success &&
        parent_a.children()[0] == child.id() && order_stack.redo(context).success &&
        parent_a.children()[1] == child.id(),
        "Same-parent ordering Undo/Redo failed");

    EditorCommandStack rejected(8);
    rejected.set_scope("project", "scene");
    passed &= require(
        rejected.execute(command(child.id(), parent_a.id(), 1, false), context)
                .category == EditorCommandError::Cancelled &&
            rejected.undo_count() == 0,
        "NoChange command entered history");
    passed &= require(
        !rejected.execute(command(parent_a.id(), child.id(), 0, false), context)
             .success && rejected.undo_count() == 0,
        "Cycle request entered history");
    passed &= require(
        !rejected.execute(command(
            child.id(), GameObjectId::from_string("missing"), 0, false),
            context).success && rejected.undo_count() == 0,
        "Missing Parent request entered history");
    EditorCommandContext wrong_scene{"project", "other", 8, &resolver};
    passed &= require(
        command(child.id(), {}, 0, false)->execute(wrong_scene).category ==
            EditorCommandError::SceneMismatch,
        "Scene scope mismatch was accepted");

    EditorCommandContext wrong_project{"other-project", "scene", 7, &resolver};
    passed &= require(
        command(child.id(), {}, 0, false)->execute(wrong_project).category ==
            EditorCommandError::ProjectMismatch,
        "Project scope mismatch was accepted");

    Resolver parent_loss;
    GameObject& old_parent = parent_loss.objects.create("Old Parent");
    GameObject& new_parent = parent_loss.objects.create("New Parent");
    GameObject& moved = parent_loss.objects.create("Moved");
    old_parent.add_component<TransformComponent>();
    new_parent.add_component<TransformComponent>();
    moved.add_component<TransformComponent>();
    parent_loss.objects.set_parent_at(moved.id(), old_parent.id(), 0);
    EditorCommandContext loss_context{"project", "loss", 9, &parent_loss};
    EditorCommandStack loss_stack(8);
    loss_stack.set_scope("project", "loss");
    passed &= require(loss_stack.execute(
        command(moved.id(), new_parent.id(), 0, false,
                "project", "loss", 9), loss_context).success,
        "Parent-loss setup execute failed");
    parent_loss.objects.remove(old_parent.id());
    passed &= require(
        !loss_stack.undo(loss_context).success &&
            moved.parent_id() == new_parent.id(),
        "Undo with deleted original Parent partially changed hierarchy");

    Resolver redo_parent_loss;
    GameObject& redo_old = redo_parent_loss.objects.create("Redo Old");
    GameObject& redo_new = redo_parent_loss.objects.create("Redo New");
    GameObject& redo_moved = redo_parent_loss.objects.create("Redo Moved");
    redo_old.add_component<TransformComponent>();
    redo_new.add_component<TransformComponent>();
    redo_moved.add_component<TransformComponent>();
    redo_parent_loss.objects.set_parent_at(redo_moved.id(), redo_old.id(), 0);
    EditorCommandContext redo_loss_context{
        "project", "redo-loss", 10, &redo_parent_loss};
    EditorCommandStack redo_loss_stack(8);
    redo_loss_stack.set_scope("project", "redo-loss");
    passed &= require(redo_loss_stack.execute(
        command(redo_moved.id(), redo_new.id(), 0, false,
                "project", "redo-loss", 10), redo_loss_context).success &&
            redo_loss_stack.undo(redo_loss_context).success,
        "Redo Parent-loss setup failed");
    redo_parent_loss.objects.remove(redo_new.id());
    passed &= require(
        !redo_loss_stack.redo(redo_loss_context).success &&
            redo_moved.parent_id() == redo_old.id(),
        "Redo with deleted target Parent partially changed hierarchy");

    EditorCommandStack capacity_stack(8);
    capacity_stack.set_scope("project", "redo-loss");
    capacity_stack.set_history_memory_budget(1);
    passed &= require(capacity_stack.execute(
        command(redo_moved.id(), {}, 0, false,
                "project", "redo-loss", 10), redo_loss_context).success &&
            capacity_stack.undo_count() == 0 &&
            capacity_stack.history_memory_bytes() == 0,
        "Reparent command was not charged to history capacity");

    resolver.objects.remove(child.id());
    passed &= require(!order_stack.undo(context).success,
        "Undo accepted a missing target object");
    return passed ? 0 : 1;
}
