#include "../../src/editor/AddComponentCommand.h"
#include "../../src/editor/EditorCommandStack.h"

#include <iostream>
#include <unordered_map>
#include <unordered_set>

namespace {

class AddResolver final :
    public sentwin::editor::IAddComponentCommandTargetResolver {
public:
    sentwin::editor::EditorCommandResult add_component_for_command(
        const GameObjectId& id,
        ComponentType type,
        sentwin::scene::ComponentSnapshot& created) override {
        if (!objects.contains(id))
            return sentwin::editor::EditorCommandResult::failed(
                "object missing", sentwin::editor::EditorCommandStatus::TargetMissing);
        if (components.contains(id))
            return sentwin::editor::EditorCommandResult::no_change(
                "component already exists");
        if (type != ComponentType::Camera && type != ComponentType::Behavior &&
            type != ComponentType::BoxCollider && type != ComponentType::SphereCollider &&
            type != ComponentType::Rigidbody)
            return sentwin::editor::EditorCommandResult::failed(
                "unsupported test component",
                sentwin::editor::EditorCommandStatus::InvalidProperty);
        if (type == ComponentType::Camera)
            created = sentwin::scene::CameraSnapshot{61.0f, 0.25f, 2048.0f};
        else if (type == ComponentType::Behavior)
            created = sentwin::scene::BehaviorSnapshot{
                {"missing.behavior.command"}, true,
                {{"speed", 3.0f}}, 10};
        else if (type == ComponentType::BoxCollider)
            created = sentwin::scene::BoxColliderSnapshot{};
        else if (type == ComponentType::Rigidbody)
            created = sentwin::scene::RigidbodySnapshot{};
        else
            created = sentwin::scene::SphereColliderSnapshot{};
        components.emplace(id, created);
        return sentwin::editor::EditorCommandResult::ok();
    }

    sentwin::editor::EditorCommandResult remove_component_for_command(
        const GameObjectId& id,
        ComponentType) override {
        if (!objects.contains(id))
            return sentwin::editor::EditorCommandResult::failed(
                "object missing", sentwin::editor::EditorCommandStatus::TargetMissing);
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
        if (components.contains(id))
            return sentwin::editor::EditorCommandResult::no_change(
                "component already exists");
        if (!sentwin::scene::validate_component_snapshot(snapshot).success)
            return sentwin::editor::EditorCommandResult::failed(
                "invalid snapshot",
                sentwin::editor::EditorCommandStatus::InvalidSnapshot);
        components.emplace(id, snapshot);
        return sentwin::editor::EditorCommandResult::ok();
    }

    bool supports_scene_revision() const override { return true; }
    uint64_t current_scene_revision_state_id() const override {
        return revision;
    }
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

std::unique_ptr<sentwin::editor::AddComponentCommand> command(
    const GameObjectId& id,
    std::string project = "project",
    std::string scene = "scene",
    uint64_t generation = 1,
    ComponentType type = ComponentType::Camera) {
    return std::make_unique<sentwin::editor::AddComponentCommand>(
        std::move(project), std::move(scene), generation,
        id, type);
}

} // namespace

int main() {
    using namespace sentwin::editor;
    bool passed = true;
    AddResolver resolver;
    const GameObjectId object = GameObjectId::from_string("camera-owner");
    resolver.objects.insert(object);
    EditorCommandContext context{"project", "scene", 1, &resolver};
    EditorCommandStack stack(16, std::chrono::milliseconds(500), 1024 * 1024);
    stack.set_scope(context.command_scope());

    auto add = command(object);
    const auto* add_view = add.get();
    passed &= require(stack.execute(std::move(add), context).success &&
        resolver.components.contains(object) && stack.can_undo() &&
        resolver.revision == 2 && add_view->snapshot().has_value(),
        "Add did not create a component, snapshot, history, and revision");
    const std::size_t snapshot_bytes = stack.statistics().snapshot_bytes;
    passed &= require(snapshot_bytes >= sizeof(AddComponentCommand) &&
        snapshot_bytes >= add_view->estimated_snapshot_bytes(),
        "Add snapshot was not included in history byte accounting");

    // Later edits must not replace the command's first-execute snapshot.
    resolver.components[object] =
        sentwin::scene::CameraSnapshot{25.0f, 1.0f, 10.0f};
    passed &= require(stack.undo(context).success &&
        !resolver.components.contains(object) && resolver.revision == 1,
        "Undo Add did not remove the component or restore revision");
    passed &= require(stack.redo(context).success &&
        resolver.components.contains(object) && resolver.revision == 2,
        "Redo Add did not restore the component or revision");
    const auto& restored = std::get<sentwin::scene::CameraSnapshot>(
        resolver.components.at(object));
    passed &= require(restored.field_of_view_degrees == 61.0f &&
        restored.near_plane == 0.25f && restored.far_plane == 2048.0f,
        "Redo did not use the original full component snapshot");

    const GameObjectId behavior_object =
        GameObjectId::from_string("behavior-owner");
    resolver.objects.insert(behavior_object);
    passed &= require(stack.execute(command(behavior_object, "project", "scene", 1,
            ComponentType::Behavior), context).success &&
            stack.undo(context).success && stack.redo(context).success &&
            std::get<sentwin::scene::BehaviorSnapshot>(
                resolver.components.at(behavior_object)).behavior_type_id.value ==
                "missing.behavior.command",
        "Behavior Add/Undo/Redo did not preserve its snapshot");

    for (const auto type : {ComponentType::BoxCollider,
                            ComponentType::SphereCollider, ComponentType::Rigidbody}) {
        const GameObjectId collider_object = GameObjectId::from_string(
            type == ComponentType::BoxCollider ? "box-owner" :
            type == ComponentType::SphereCollider ? "sphere-owner" : "body-owner");
        resolver.objects.insert(collider_object);
        passed &= require(stack.execute(command(collider_object, "project", "scene", 1,
                type), context).success &&
                sentwin::scene::component_type(resolver.components.at(collider_object)) == type &&
                stack.undo(context).success &&
                !resolver.components.contains(collider_object) &&
                stack.redo(context).success &&
                sentwin::scene::component_type(resolver.components.at(collider_object)) == type,
            "Collider Add/Undo/Redo did not retain its component type");
    }

    const auto script_owner = GameObjectId::from_string("script-owner");
    resolver.objects.insert(script_owner);
    sentwin::scene::ScriptSnapshot selected_script{
        "script-source-uuid", "script.stable-type-id", true, {{"speed", 3.0f}}};
    const auto add_script = stack.execute(std::make_unique<AddComponentCommand>(
        "project", "scene", 1, script_owner, ComponentType::Script,
        sentwin::scene::ComponentSnapshot{selected_script}), context);
    passed &= require(add_script.success &&
        std::get<sentwin::scene::ScriptSnapshot>(resolver.components.at(script_owner)).script_type_id == selected_script.script_type_id &&
        stack.undo(context).success && !resolver.components.contains(script_owner) &&
        stack.redo(context).success &&
        std::get<sentwin::scene::ScriptSnapshot>(resolver.components.at(script_owner)).script_asset_uuid == selected_script.script_asset_uuid,
        "Named Script attachment did not preserve binding in a single Undo/Redo command");

    const auto history_before_duplicate = stack.statistics().undo_count;
    auto duplicate = stack.execute(command(object), context);
    passed &= require(duplicate.status() == EditorCommandStatus::NoChange &&
        stack.statistics().undo_count == history_before_duplicate,
        "Duplicate Add entered command history");

    const GameObjectId missing = GameObjectId::from_string("missing-owner");
    auto missing_result = stack.execute(command(missing), context);
    passed &= require(missing_result.status() == EditorCommandStatus::TargetMissing &&
        stack.statistics().undo_count == history_before_duplicate,
        "Missing object Add entered history");

    AddResolver scoped_resolver;
    scoped_resolver.objects.insert(object);
    EditorCommandContext wrong_scope{"other-project", "scene", 1, &scoped_resolver};
    EditorCommandStack scoped_stack;
    scoped_stack.set_scope(EditorCommandScope{"project", "scene", 1});
    auto scope_result = scoped_stack.execute(command(object), wrong_scope);
    passed &= require(scope_result.status() == EditorCommandStatus::ProjectMismatch &&
        scoped_resolver.components.empty() && !scoped_stack.can_undo(),
        "Scope mismatch modified the target or entered history");

    return passed ? 0 : 1;
}
