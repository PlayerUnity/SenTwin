#include "../../src/editor/GameObjectPropertyCommands.h"
#include "../../src/editor/EditorCommandStack.h"
#include "../../src/editor/EditorTransaction.h"
#include "../../src/editor/EditorShortcutRouting.h"
#include "../../src/scene/GameObjectContainer.h"

#include <iostream>
#include <memory>

namespace {

class GameObjectResolver final :
    public sentwin::editor::IGameObjectPropertyCommandTargetResolver {
public:
    sentwin::editor::EditorCommandResult rename_game_object(
        const GameObjectId& id,
        const std::string& name) override {
        GameObject* object = objects.find(id);
        if (object == nullptr)
            return sentwin::editor::EditorCommandResult::failed("missing object");
        object->set_name(name);
        ++scene_sync_count;
        return sentwin::editor::EditorCommandResult::ok();
    }

    sentwin::editor::EditorCommandResult set_game_object_active(
        const GameObjectId& id,
        bool active) override {
        GameObject* object = objects.find(id);
        if (object == nullptr)
            return sentwin::editor::EditorCommandResult::failed("missing object");
        object->set_active(active);
        ++scene_sync_count;
        return sentwin::editor::EditorCommandResult::ok();
    }

    sentwin::editor::EditorCommandResult set_game_object_layer(
        const GameObjectId& id, std::uint8_t layer) override {
        GameObject* object = objects.find(id);
        if (!object)
            return sentwin::editor::EditorCommandResult::failed("missing object");
        if (!object->set_layer(layer))
            return sentwin::editor::EditorCommandResult::failed("invalid layer");
        ++scene_sync_count;
        return sentwin::editor::EditorCommandResult::ok();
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
    using namespace sentwin::editor;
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
    stack.clear();
    passed &= check(stack.execute(std::make_unique<SetGameObjectLayerCommand>(
        "scene-a", child.id(), 0, 7), context).success && child.layer() == 7,
        "Layer command should execute");
    passed &= check(stack.undo(context).success && child.layer() == 0,
        "Layer command should undo");
    passed &= check(stack.redo(context).success && child.layer() == 7,
        "Layer command should redo");
    passed &= check(child.set_layer(0), "Layer test reset failed");

    // Inspector's continuous text input is one transaction/history item.
    stack.clear();
    EditorEditSession rename;
    passed &= check(rename.begin_edit(
        EditorEditDescriptor{
            .project_uuid = context.project_id,
            .scene_id = context.scene_id,
            .scene_generation = context.scene_generation,
            .game_object_id = child.id(),
            .component_type = ComponentType::Unknown,
            .merge_key = "game-object-name:child",
            .source = EditorEditSource::Inspector,
            .before_value = std::string("Pump")},
        std::make_unique<RenameGameObjectCommand>(
            "scene-a", child.id(), "Pump", "Pump"), context).success,
        "Rename transaction should begin");
    passed &= check(rename.preview_update(std::string("Pump A"),
        std::make_unique<RenameGameObjectCommand>(
            "scene-a", child.id(), "Pump", "Pump A"), context).success,
        "Rename transaction should accept text");
    passed &= check(rename.preview_update(std::string("Pump Final"),
        std::make_unique<RenameGameObjectCommand>(
            "scene-a", child.id(), "Pump", "Pump Final"), context).success,
        "Rename transaction should merge text");
    passed &= check(rename.commit(stack, context).success,
        "Rename transaction should commit");
    passed &= check(stack.undo_count() == 1 && child.name() == "Pump Final",
        "Continuous rename should produce one history entry");
    passed &= check(!should_route_scene_shortcuts(true, true, true) &&
        !should_route_scene_shortcuts(true, false, true) &&
        should_route_scene_shortcuts(true, false, false),
        "Text Ctrl+Z/Y/C/V routing leaked into Scene shortcuts");

    // Escape restores the complete Before string and creates no history.
    stack.clear();
    EditorEditSession escaped;
    const std::string escape_before = child.name();
    passed &= check(escaped.begin(
            std::make_unique<RenameGameObjectCommand>(
                "scene-a", child.id(), escape_before, escape_before),
            context).success &&
        escaped.preview_update(std::string("Temporary"),
            std::make_unique<RenameGameObjectCommand>(
                "scene-a", child.id(), escape_before, "Temporary"),
            context).success && child.name() == "Temporary" &&
        escaped.cancel_edit(context).success &&
        child.name() == escape_before && stack.undo_count() == 0,
        "Escape did not restore the full Before name without history");

    // Empty input is invalid and is rolled back instead of being committed.
    EditorEditSession empty_name;
    passed &= check(empty_name.begin(
            std::make_unique<RenameGameObjectCommand>(
                "scene-a", child.id(), child.name(), child.name()),
            context).success &&
        !empty_name.preview_update(std::string{},
            std::make_unique<RenameGameObjectCommand>(
                "scene-a", child.id(), child.name(), ""), context).success &&
        empty_name.cancel_edit(context).success &&
        child.name() == escape_before && stack.undo_count() == 0,
        "Empty GameObject name was committed or not restored");

    // Deleting the stable-ID target during text editing must only cancel.
    GameObject& transient = resolver.objects.create(
        "Transient", GameObjectId::from_string("transient"));
    const GameObjectId transient_id = transient.id();
    EditorEditSession deleted_target;
    passed &= check(deleted_target.begin(
            std::make_unique<RenameGameObjectCommand>(
                "scene-a", transient_id, "Transient", "Transient"),
            context).success &&
        deleted_target.preview_update(std::string("Transient Edit"),
            std::make_unique<RenameGameObjectCommand>(
                "scene-a", transient_id, "Transient", "Transient Edit"),
            context).success,
        "Deleted-target rename session could not begin");
    resolver.objects.remove(transient_id);
    passed &= check(!deleted_target.cancel_edit(context).success &&
        !deleted_target.active() && stack.undo_count() == 0,
        "Deleting an edited object left a text session or history entry");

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
