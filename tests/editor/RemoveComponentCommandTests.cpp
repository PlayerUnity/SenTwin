#include "../../src/editor/EditorCommandStack.h"
#include "../../src/editor/RemoveComponentCommand.h"

#include <iostream>
#include <unordered_map>
#include <unordered_set>

namespace {

class RemoveResolver final :
    public sentwin::editor::IRemoveComponentCommandTargetResolver {
public:
    sentwin::editor::EditorCommandResult capture_component_for_command(
        const GameObjectId& id,
        ComponentType type,
        sentwin::scene::ComponentSnapshot& snapshot) const override {
        if (!objects.contains(id))
            return sentwin::editor::EditorCommandResult::failed(
                "object missing", sentwin::editor::EditorCommandStatus::TargetMissing);
        const auto found = components.find(id);
        if (found == components.end() ||
            sentwin::scene::component_type(found->second) != type)
            return sentwin::editor::EditorCommandResult::failed(
                "component missing",
                sentwin::editor::EditorCommandStatus::ComponentMissing);
        snapshot = found->second;
        return sentwin::editor::EditorCommandResult::ok();
    }

    sentwin::editor::EditorCommandResult remove_component_for_command(
        const GameObjectId& id,
        ComponentType type) override {
        if (!objects.contains(id))
            return sentwin::editor::EditorCommandResult::failed(
                "object missing", sentwin::editor::EditorCommandStatus::TargetMissing);
        if (type == ComponentType::Transform)
            return sentwin::editor::EditorCommandResult::failed(
                "Transform is required",
                sentwin::editor::EditorCommandStatus::InvalidProperty);
        if (components.erase(id) == 0)
            return sentwin::editor::EditorCommandResult::failed(
                "component missing",
                sentwin::editor::EditorCommandStatus::ComponentMissing);
        return sentwin::editor::EditorCommandResult::ok();
    }

    sentwin::editor::EditorCommandResult restore_component_for_command(
        const GameObjectId& id,
        const sentwin::scene::ComponentSnapshot& snapshot) override {
        if (!objects.contains(id))
            return sentwin::editor::EditorCommandResult::failed(
                "object missing", sentwin::editor::EditorCommandStatus::TargetMissing);
        if (!sentwin::scene::validate_component_snapshot(snapshot).success)
            return sentwin::editor::EditorCommandResult::failed(
                "snapshot invalid",
                sentwin::editor::EditorCommandStatus::InvalidSnapshot);
        if (components.contains(id))
            return sentwin::editor::EditorCommandResult::no_change(
                "component already exists");
        components.emplace(id, snapshot);
        return sentwin::editor::EditorCommandResult::ok();
    }

    bool supports_scene_revision() const override { return true; }
    uint64_t current_scene_revision_state_id() const override { return revision; }
    uint64_t record_scene_command_mutation() override {
        return revision = next_revision++;
    }
    bool restore_scene_command_state(uint64_t state) override {
        revision = state;
        return state != 0;
    }

    std::unordered_set<GameObjectId> objects;
    std::unordered_map<GameObjectId, sentwin::scene::ComponentSnapshot> components;
    uint64_t revision = 1;
    uint64_t next_revision = 2;
};

bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

std::unique_ptr<sentwin::editor::RemoveComponentCommand> command(
    const GameObjectId& id,
    ComponentType type = ComponentType::Camera,
    std::string project = "project",
    std::string scene = "scene",
    uint64_t generation = 1) {
    return std::make_unique<sentwin::editor::RemoveComponentCommand>(
        std::move(project), std::move(scene), generation, id, type);
}

} // namespace

int main() {
    using namespace sentwin::editor;
    using namespace sentwin::scene;
    bool passed = true;
    RemoveResolver resolver;
    const GameObjectId object = GameObjectId::from_string("camera-owner");
    resolver.objects.insert(object);
    resolver.components.emplace(
        object, CameraSnapshot{68.0f, 0.2f, 4096.0f});
    EditorCommandContext context{"project", "scene", 1, &resolver};
    EditorCommandStack stack(16);
    stack.set_scope(context.command_scope());

    auto remove = command(object);
    const auto* remove_view = remove.get();
    passed &= require(stack.execute(std::move(remove), context).success &&
        !resolver.components.contains(object) && remove_view->snapshot() &&
        resolver.revision == 2,
        "Remove did not capture then delete the component");
    passed &= require(stack.undo(context).success &&
        resolver.components.contains(object) && resolver.revision == 1,
        "Undo Remove did not restore the component and revision");
    const auto& restored = std::get<CameraSnapshot>(
        resolver.components.at(object));
    passed &= require(restored.field_of_view_degrees == 68.0f &&
        restored.near_plane == 0.2f && restored.far_plane == 4096.0f,
        "Undo Remove did not restore the captured data");
    passed &= require(stack.redo(context).success &&
        !resolver.components.contains(object) && resolver.revision == 2,
        "Redo Remove did not remove the component again");

    const GameObjectId behavior_object =
        GameObjectId::from_string("behavior-owner");
    resolver.objects.insert(behavior_object);
    resolver.components.emplace(behavior_object,
        BehaviorSnapshot{{"missing.behavior.command"}, false,
            {{"asset", BehaviorAssetUuid{"asset-missing"}}}, 30});
    passed &= require(stack.execute(command(
            behavior_object, ComponentType::Behavior), context).success &&
            stack.undo(context).success &&
            std::get<BehaviorSnapshot>(resolver.components.at(behavior_object))
                .behavior_type_id.value == "missing.behavior.command" &&
            stack.redo(context).success &&
            !resolver.components.contains(behavior_object),
        "Behavior Remove/Undo/Redo did not preserve its snapshot");

    const GameObjectId body_object = GameObjectId::from_string("body-owner");
    resolver.objects.insert(body_object);
    resolver.components.emplace(body_object, RigidbodySnapshot{
        RigidbodyMotionType::Kinematic, 3.0f});
    passed &= require(stack.execute(command(body_object, ComponentType::Rigidbody),
            context).success && !resolver.components.contains(body_object) &&
            stack.undo(context).success &&
            std::get<RigidbodySnapshot>(resolver.components.at(body_object)).mass == 3.0f &&
            stack.redo(context).success &&
            !resolver.components.contains(body_object),
        "Rigidbody Remove/Undo/Redo lost its snapshot");

    for (const auto type : {ComponentType::BoxCollider,
                            ComponentType::SphereCollider}) {
        const GameObjectId collider_object = GameObjectId::from_string(
            type == ComponentType::BoxCollider ? "box-owner" : "sphere-owner");
        resolver.objects.insert(collider_object);
        if (type == ComponentType::BoxCollider)
            resolver.components.emplace(collider_object,
                BoxColliderSnapshot{{false, {1.0f, 2.0f, 3.0f}, true, 4, false},
                    {2.0f, 3.0f, 4.0f}});
        else
            resolver.components.emplace(collider_object,
                SphereColliderSnapshot{{false, {1.0f, 2.0f, 3.0f}, true, 4, false},
                    0.75f});
        passed &= require(stack.execute(command(collider_object, type), context).success &&
                !resolver.components.contains(collider_object) &&
                stack.undo(context).success &&
                resolver.components.contains(collider_object) &&
                component_type(resolver.components.at(collider_object)) == type &&
                (type == ComponentType::BoxCollider
                    ? std::get<BoxColliderSnapshot>(resolver.components.at(collider_object)).size ==
                        glm::vec3(2.0f, 3.0f, 4.0f)
                    : std::get<SphereColliderSnapshot>(resolver.components.at(collider_object)).radius ==
                        0.75f) &&
                stack.redo(context).success &&
                !resolver.components.contains(collider_object),
            "Collider Remove/Undo/Redo did not restore its snapshot");
    }

    const GameObjectId missing_component =
        GameObjectId::from_string("missing-component-owner");
    resolver.objects.insert(missing_component);
    const auto history_before_failure = stack.statistics().undo_count;
    auto missing_component_result = stack.execute(
        command(missing_component), context);
    passed &= require(
        missing_component_result.status() == EditorCommandStatus::ComponentMissing &&
        stack.statistics().undo_count == history_before_failure,
        "Missing component Remove entered history");

    const GameObjectId missing_object = GameObjectId::from_string("missing-object");
    auto missing_object_result = stack.execute(command(missing_object), context);
    passed &= require(
        missing_object_result.status() == EditorCommandStatus::TargetMissing &&
        stack.statistics().undo_count == history_before_failure,
        "Deleted object Remove entered history");

    const GameObjectId transform_object =
        GameObjectId::from_string("transform-owner");
    resolver.objects.insert(transform_object);
    resolver.components.emplace(transform_object, TransformSnapshot{});
    auto transform_result = stack.execute(
        command(transform_object, ComponentType::Transform), context);
    passed &= require(transform_result.status() == EditorCommandStatus::InvalidProperty &&
        resolver.components.contains(transform_object),
        "Transform removal was not rejected");

    RemoveResolver corrupt_resolver;
    const GameObjectId corrupt_id = GameObjectId::from_string("corrupt-owner");
    corrupt_resolver.objects.insert(corrupt_id);
    corrupt_resolver.components.emplace(corrupt_id, CameraSnapshot{});
    EditorCommandContext corrupt_context{"project", "scene", 1, &corrupt_resolver};
    EditorCommandStack corrupt_stack;
    corrupt_stack.set_scope(corrupt_context.command_scope());
    auto corrupt_command = command(corrupt_id);
    auto* corrupt_view = corrupt_command.get();
    passed &= require(corrupt_stack.execute(
        std::move(corrupt_command), corrupt_context).success,
        "Corrupt snapshot fixture failed");
    auto& mutable_snapshot = const_cast<std::optional<ComponentSnapshot>&>(
        corrupt_view->snapshot());
    std::get<CameraSnapshot>(*mutable_snapshot).version =
        kComponentSnapshotVersion + 1;
    auto corrupt_undo = corrupt_stack.undo(corrupt_context);
    passed &= require(corrupt_undo.status() == EditorCommandStatus::InvalidSnapshot &&
        !corrupt_resolver.components.contains(corrupt_id) &&
        corrupt_stack.can_undo(),
        "Corrupt snapshot partially restored or moved history");

    RemoveResolver scoped_resolver;
    scoped_resolver.objects.insert(object);
    scoped_resolver.components.emplace(object, CameraSnapshot{});
    EditorCommandContext wrong_project{"other-project", "scene", 1, &scoped_resolver};
    EditorCommandStack scoped_stack;
    scoped_stack.set_scope(EditorCommandScope{"project", "scene", 1});
    auto mismatch = scoped_stack.execute(command(object), wrong_project);
    passed &= require(mismatch.status() == EditorCommandStatus::ProjectMismatch &&
        scoped_resolver.components.contains(object) && !scoped_stack.can_undo(),
        "Project mismatch modified a component");

    RemoveResolver scene_resolver;
    scene_resolver.objects.insert(object);
    scene_resolver.components.emplace(object, CameraSnapshot{});
    EditorCommandContext wrong_scene{"project", "other-scene", 1, &scene_resolver};
    EditorCommandStack scene_stack;
    scene_stack.set_scope(EditorCommandScope{"project", "scene", 1});
    auto scene_mismatch = scene_stack.execute(command(object), wrong_scene);
    passed &= require(
        scene_mismatch.status() == EditorCommandStatus::SceneMismatch &&
        scene_resolver.components.contains(object) && !scene_stack.can_undo(),
        "Scene mismatch modified a component");

    // Undo creates Redo history. A new successful command must release it.
    RemoveResolver branch_resolver;
    const GameObjectId first = GameObjectId::from_string("first-owner");
    const GameObjectId second = GameObjectId::from_string("second-owner");
    branch_resolver.objects.insert(first);
    branch_resolver.objects.insert(second);
    branch_resolver.components.emplace(first, CameraSnapshot{});
    branch_resolver.components.emplace(second, CameraSnapshot{});
    EditorCommandContext branch_context{"project", "scene", 1, &branch_resolver};
    EditorCommandStack branch_stack;
    branch_stack.set_scope(branch_context.command_scope());
    passed &= require(branch_stack.execute(command(first), branch_context).success &&
        branch_stack.undo(branch_context).success && branch_stack.can_redo() &&
        branch_stack.execute(command(second), branch_context).success &&
        !branch_stack.can_redo(),
        "New Remove command did not clear Redo history");

    return passed ? 0 : 1;
}
