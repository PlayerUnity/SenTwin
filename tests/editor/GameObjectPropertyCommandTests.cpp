#include "../../src/editor/GameObjectPropertyCommands.h"
#include "../../src/editor/EditorCommandStack.h"
#include "../../src/editor/EditorTransaction.h"
#include "../../src/scene/GameObjectContainer.h"

#include <iostream>
#include <memory>

namespace {

class GameObjectResolver final :
    public nexus::editor::IGameObjectPropertyCommandTargetResolver {
public:
    nexus::editor::EditorCommandResult rename_game_object(
        const GameObjectId& id,
        const std::string& name) override {
        GameObject* object = objects.find(id);
        if (object == nullptr)
            return nexus::editor::EditorCommandResult::failed("missing object");
        object->set_name(name);
        ++scene_sync_count;
        return nexus::editor::EditorCommandResult::ok();
    }

    nexus::editor::EditorCommandResult set_game_object_active(
        const GameObjectId& id,
        bool active) override {
        GameObject* object = objects.find(id);
        if (object == nullptr)
            return nexus::editor::EditorCommandResult::failed("missing object");
        object->set_active(active);
        ++scene_sync_count;
        return nexus::editor::EditorCommandResult::ok();
    }

    GameObjectContainer objects;
    int scene_sync_count = 0;
};

bool check(bool value, const char* message) {
    if (value) return true;
    std::cerr << "FAILED: " << message << '\n';
    return false;
}

} // namespace

int main() {
    using namespace nexus::editor;
    bool passed = true;
    GameObjectResolver resolver;
    GameObject& parent = resolver.objects.create(
        "Parent", GameObjectId::from_string("parent"));
    GameObject& child = resolver.objects.create(
        "Child", GameObjectId::from_string("child"));
    resolver.objects.set_parent(child.id(), parent.id());

    EditorCommandContext context{
        "project-a", "scene-a", 1, &resolver};
    EditorCommandStack stack(16);
    stack.set_scope("project-a", "scene-a");

    passed &= check(stack.execute(
        std::make_unique<RenameGameObjectCommand>(
            "scene-a", child.id(), "Child", "Pump"), context).success,
        "Rename should execute");
    passed &= check(child.name() == "Pump", "Rename should update the object");
    passed &= check(stack.undo(context).success && child.name() == "Child",
        "Rename should undo");
    passed &= check(stack.redo(context).success && child.name() == "Pump",
        "Rename should redo");

    // Inspector's continuous text input is one transaction/history item.
    stack.clear();
    EditorTransaction rename;
    passed &= check(rename.begin(
        std::make_unique<RenameGameObjectCommand>(
            "scene-a", child.id(), "Pump", "Pump"), context).success,
        "Rename transaction should begin");
    passed &= check(rename.update(
        std::make_unique<RenameGameObjectCommand>(
            "scene-a", child.id(), "Pump", "Pump A"), context).success,
        "Rename transaction should accept text");
    passed &= check(rename.update(
        std::make_unique<RenameGameObjectCommand>(
            "scene-a", child.id(), "Pump", "Pump Final"), context).success,
        "Rename transaction should merge text");
    passed &= check(rename.commit(stack, context).success,
        "Rename transaction should commit");
    passed &= check(stack.undo_count() == 1 && child.name() == "Pump Final",
        "Continuous rename should produce one history entry");

    stack.clear();
    passed &= check(stack.execute(
        std::make_unique<SetGameObjectActiveCommand>(
            "scene-a", parent.id(), true, false), context).success,
        "Parent Active should execute");
    passed &= check(!resolver.objects.active_in_hierarchy(parent.id()),
        "Inactive parent should be inactive in hierarchy");
    passed &= check(!resolver.objects.active_in_hierarchy(child.id()),
        "Inactive parent should make its child effectively inactive");
    passed &= check(stack.undo(context).success,
        "Parent Active should undo");
    passed &= check(resolver.objects.active_in_hierarchy(child.id()),
        "Undo should reactivate the child hierarchy");

    // History keeps IDs only and fails safely after target deletion.
    stack.clear();
    passed &= check(stack.execute(
        std::make_unique<SetGameObjectActiveCommand>(
            "scene-a", child.id(), true, false), context).success,
        "Child Active should execute");
    resolver.objects.remove(child.id());
    passed &= check(!stack.undo(context).success,
        "Undo after object deletion should fail safely");

    // Switching Scene scope clears previous history.
    stack.set_scope("project-a", "scene-b");
    passed &= check(!stack.can_undo() && !stack.can_redo(),
        "Scene switch should clear GameObject command history");

    return passed ? 0 : 1;
}
