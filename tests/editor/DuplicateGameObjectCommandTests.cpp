#include "../../src/editor/DuplicateGameObjectCommand.h"
#include "../../src/editor/HierarchyCommandGroup.h"
#include "../../src/editor/EditorCommandStack.h"
#include "../../src/scene/ModelRuntimeResourceReferences.h"

#include <iostream>
#include <memory>
#include <unordered_map>

namespace sentwin::scene {
std::size_t estimate_memory_bytes(
    const GameObjectSubtreeSnapshot& snapshot) noexcept {
    return sizeof(snapshot) + snapshot.root.name.capacity();
}
}

namespace {
using sentwin::scene::ClonedGameObjectSubtreeSnapshot;
using sentwin::scene::GameObjectSubtreeSnapshot;

GameObjectSubtreeSnapshot snapshot(
    const char* id, const char* name, const GameObjectId& parent = {},
    std::size_t index = 0) {
    GameObjectSubtreeSnapshot result;
    result.root_id = GameObjectId::from_string(id);
    result.original_parent_id = parent;
    result.original_sibling_index = index;
    result.root.id = result.root_id;
    result.root.parent_id = parent;
    result.root.name = name;
    result.root.components.emplace_back(sentwin::scene::TransformSnapshot{});
    return result;
}

class SceneResolver final :
    public sentwin::editor::IDuplicateGameObjectCommandTargetResolver {
public:
    std::optional<GameObjectSubtreeSnapshot> capture_duplicate_source(
        const GameObjectId& id, std::string* error) const override {
        const auto found = objects.find(id);
        if (found != objects.end()) return found->second;
        if (error) *error = "source missing";
        return std::nullopt;
    }

    std::optional<ClonedGameObjectSubtreeSnapshot> clone_duplicate_source(
        const GameObjectSubtreeSnapshot& source,
        std::string* error) const override {
        std::string duplicate_name;
        for (uint32_t suffix = 1;; ++suffix) {
            duplicate_name = source.root.name + " (" +
                std::to_string(suffix) + ")";
            bool exists = false;
            for (const auto& [id, object] : objects)
                if (object.root.name == duplicate_name) {
                    exists = true;
                    break;
                }
            if (!exists) break;
        }
        auto cloned = sentwin::scene::clone_subtree_snapshot(
            source, std::move(duplicate_name), error);
        if (cloned && corrupt_clone) cloned->snapshot.root.id = {};
        return cloned;
    }

    sentwin::editor::EditorCommandResult restore_duplicate_subtree(
        const GameObjectSubtreeSnapshot& value,
        const GameObjectId& parent_id,
        std::size_t sibling_index) override {
        if (parent_id.valid() && !objects.contains(parent_id))
            return sentwin::editor::EditorCommandResult::failed(
                "parent missing",
                sentwin::editor::EditorCommandError::TargetMissing);
        if (objects.contains(value.root_id))
            return sentwin::editor::EditorCommandResult::failed("duplicate ID");
        restored_parent = parent_id;
        restored_index = sibling_index;
        objects.emplace(value.root_id, value);
        if (has_model(value.root)) {
            runtime_references.set_owner_references(
                ModelRuntimeReferenceClass::Instance,
                "instance:" + value.root_id.value(), runtime_resources());
        }
        return sentwin::editor::EditorCommandResult::ok();
    }

    sentwin::editor::EditorCommandResult delete_duplicate_subtree(
        const GameObjectId& id) override {
        if (!objects.erase(id))
            return sentwin::editor::EditorCommandResult::failed(
                "target missing",
                sentwin::editor::EditorCommandError::TargetMissing);
        runtime_references.remove_owner(
            ModelRuntimeReferenceClass::Instance,
            "instance:" + id.value());
        return sentwin::editor::EditorCommandResult::ok();
    }

    bool duplicate_game_object_exists(
        const GameObjectId& id) const override {
        return objects.contains(id);
    }
    bool pickable(const GameObjectId& id) const {
        return objects.contains(id);
    }

    sentwin::editor::DuplicateGameObjectSelectionSnapshot
    capture_duplicate_selection() const override {
        return selection;
    }

    void apply_duplicate_selection(
        const sentwin::editor::DuplicateGameObjectSelectionSnapshot& previous,
        const GameObjectId& duplicate_root_id,
        bool restore_previous) override {
        if (restore_previous) {
            selection = previous;
            std::erase_if(selection.selected_ids,
                [&](const GameObjectId& id) { return !objects.contains(id); });
            if (!objects.contains(selection.primary_id)) selection.primary_id = {};
            if (selection.model_node_object_id &&
                !objects.contains(*selection.model_node_object_id))
                selection.model_node_object_id.reset();
        } else {
            selection.selected_ids = {duplicate_root_id};
            selection.primary_id = duplicate_root_id;
            selection.model_node_object_id.reset();
        }
    }

    void mark_duplicate_scene_modified() override { ++revision; }

    static bool has_model(
        const sentwin::scene::GameObjectSubtreeNodeSnapshot& node) {
        for (const auto& component : node.components)
            if (std::holds_alternative<sentwin::scene::ModelSnapshot>(component))
                return true;
        return false;
    }
    static std::vector<ModelRuntimeResourceKey> runtime_resources() {
        return {
            {ModelRuntimeResourceType::Mesh, "mesh:shared"},
            {ModelRuntimeResourceType::Texture, "texture:shared"},
            {ModelRuntimeResourceType::Chunk, "mesh:shared", 0},
        };
    }

    std::unordered_map<GameObjectId, GameObjectSubtreeSnapshot> objects;
    GameObjectId restored_parent;
    std::size_t restored_index = 0;
    bool corrupt_clone = false;
    sentwin::editor::DuplicateGameObjectSelectionSnapshot selection;
    uint64_t revision = 0;
    ModelRuntimeResourceReferenceTracker runtime_references;
};

bool check(bool condition, const char* message) {
    if (!condition) std::cerr << "FAILED: " << message << '\n';
    return condition;
}
} // namespace

int main() {
    using namespace sentwin::editor;
    bool passed = true;
    SceneResolver scene;
    const auto parent = snapshot("parent", "Parent");
    auto source = snapshot("source", "Assembly", parent.root_id, 2);
    auto child = snapshot("child", "Part", source.root_id).root;
    source.root.children.push_back(child);
    scene.objects.emplace(parent.root_id, parent);
    scene.objects.emplace(source.root_id, source);
    scene.selection.selected_ids = {source.root_id};
    scene.selection.primary_id = source.root_id;
    scene.selection.model_node_object_id = source.root_id;
    scene.selection.model_node_index = 7;

    EditorCommandContext context{"project", "scene", 1, &scene};
    {
        SceneResolver grouped_scene;
        EditorCommandContext grouped_context{
            "project", "scene", 1, &grouped_scene};
        EditorCommandStack grouped_history(8);
        grouped_history.set_scope("project", "scene");
        std::vector<std::unique_ptr<IEditorCommand>> commands;
        commands.push_back(std::make_unique<DuplicateGameObjectCommand>(
            "project", "scene", source, GameObjectId{}, 0));
        commands.push_back(std::make_unique<DuplicateGameObjectCommand>(
            "project", "scene", source, GameObjectId{}, 1));
        passed &= check(grouped_history.execute(
            std::make_unique<HierarchyCommandGroup>(
                "Paste GameObjects", "scene", std::move(commands)),
            grouped_context).success && grouped_history.undo_count() == 1 &&
            grouped_scene.objects.size() == 2,
            "Multi-paste should be one history entry");
        passed &= check(grouped_history.undo(grouped_context).success &&
            grouped_scene.objects.empty() &&
            grouped_history.redo(grouped_context).success &&
            grouped_scene.objects.size() == 2,
            "Multi-paste undo/redo should be atomic");

        SceneResolver rollback_scene;
        EditorCommandContext rollback_context{
            "project", "scene", 1, &rollback_scene};
        EditorCommandStack rollback_history(8);
        rollback_history.set_scope("project", "scene");
        auto damaged = source;
        damaged.root.children[0].id = damaged.root.id;
        std::vector<std::unique_ptr<IEditorCommand>> failing;
        failing.push_back(std::make_unique<DuplicateGameObjectCommand>(
            "project", "scene", source, GameObjectId{}, 0));
        failing.push_back(std::make_unique<DuplicateGameObjectCommand>(
            "project", "scene", damaged, GameObjectId{}, 1));
        const auto failed = rollback_history.execute(
            std::make_unique<HierarchyCommandGroup>(
                "Paste GameObjects", "scene", std::move(failing)),
            rollback_context);
        passed &= check(!failed.success && rollback_scene.objects.empty() &&
            rollback_history.undo_count() == 0,
            "Failed multi-paste should roll back every created object");
    }
    {
        SceneResolver clipboard_scene;
        EditorCommandContext clipboard_context{
            "project", "scene", 1, &clipboard_scene};
        EditorCommandStack clipboard_history(8);
        clipboard_history.set_scope("project", "scene");
        auto pasted = std::make_unique<DuplicateGameObjectCommand>(
            "project", "scene", source, GameObjectId{}, 0);
        DuplicateGameObjectCommand* pasted_view = pasted.get();
        passed &= check(clipboard_history.execute(
            std::move(pasted), clipboard_context).success,
            "Pasting captured subtree should not require live source");
        const GameObjectId pasted_id = pasted_view->duplicate_root_id();
        passed &= check(pasted_id.valid() && pasted_id != source.root_id,
            "Paste should allocate fresh stable IDs");
        passed &= check(clipboard_history.undo(clipboard_context).success &&
            clipboard_history.redo(clipboard_context).success &&
            clipboard_scene.objects.contains(pasted_id),
            "Paste undo/redo should restore the same IDs");
        auto second_paste = std::make_unique<DuplicateGameObjectCommand>(
            "project", "scene", source, GameObjectId{}, 1);
        DuplicateGameObjectCommand* second_view = second_paste.get();
        passed &= check(clipboard_history.execute(
            std::move(second_paste), clipboard_context).success &&
            second_view->duplicate_root_id() != pasted_id,
            "A new paste should allocate a different ID mapping");
    }
    EditorCommandStack stack(16);
    stack.set_scope("project", "scene");
    auto command = std::make_unique<DuplicateGameObjectCommand>(
        "project", "scene", source.root_id);
    DuplicateGameObjectCommand* command_view = command.get();
    passed &= check(stack.execute(std::move(command), context).success,
                    "First duplicate execute should succeed");
    const GameObjectId duplicate_id = command_view->duplicate_root_id();
    const GameObjectId duplicate_child_id =
        command_view->snapshot()->root.children[0].id;
    passed &= check(
        duplicate_id.valid() && duplicate_id != source.root_id &&
            duplicate_child_id != child.id &&
            command_view->source_to_duplicate().size() == 2,
        "Duplicate should create a complete stable ID mapping");
    passed &= check(
        scene.restored_parent == parent.root_id && scene.restored_index == 3,
        "Duplicate should be inserted immediately after its source");
    passed &= check(
        scene.selection.primary_id == duplicate_id &&
            scene.selection.selected_ids.size() == 1 && scene.revision == 1,
        "Execute should select the duplicate and mark Scene modified");
    passed &= check(stack.undo(context).success &&
                        !scene.objects.contains(duplicate_id) &&
                        !scene.pickable(duplicate_id) &&
                        scene.objects.contains(source.root_id) &&
                        scene.selection.primary_id == source.root_id &&
                        scene.selection.model_node_object_id == source.root_id &&
                        scene.revision == 2,
                    "Undo should remove only the duplicate subtree");
    passed &= check(stack.redo(context).success &&
                        scene.objects.contains(duplicate_id) &&
                        scene.pickable(duplicate_id) &&
                        scene.objects.at(duplicate_id).root.children[0].id ==
                            duplicate_child_id &&
                        scene.selection.primary_id == duplicate_id &&
                        scene.revision == 3,
                    "Redo should restore the initially generated IDs");

    // Redo no longer depends on the source once the duplicate snapshot exists.
    passed &= check(stack.undo(context).success,
                    "Second undo should remove the duplicate");
    scene.objects.erase(source.root_id);
    passed &= check(stack.redo(context).success &&
                        scene.objects.contains(duplicate_id),
                    "Redo should survive later source deletion");

    // Root objects remain roots and use the next root insertion position.
    SceneResolver root_scene;
    auto root = snapshot("root-source", "Root", {}, 4);
    root_scene.objects.emplace(root.root_id, root);
    EditorCommandContext root_context{"project", "root-scene", 1, &root_scene};
    EditorCommandStack root_stack(8);
    root_stack.set_scope("project", "root-scene");
    auto root_command = std::make_unique<DuplicateGameObjectCommand>(
        "project", "root-scene", root.root_id);
    passed &= check(root_stack.execute(std::move(root_command), root_context).success &&
                        !root_scene.restored_parent.valid() &&
                        root_scene.restored_index == 5,
                    "A duplicated root should remain a root");

    SceneResolver naming_scene;
    auto cube = snapshot("cube", "Cube");
    naming_scene.objects.emplace(cube.root_id, cube);
    EditorCommandContext naming_context{
        "project", "naming-scene", 1, &naming_scene};
    EditorCommandStack naming_stack(8);
    naming_stack.set_scope("project", "naming-scene");
    passed &= check(naming_stack.execute(
        std::make_unique<DuplicateGameObjectCommand>(
            "project", "naming-scene", cube.root_id),
        naming_context).success, "First named duplicate should succeed");
    passed &= check(naming_stack.execute(
        std::make_unique<DuplicateGameObjectCommand>(
            "project", "naming-scene", cube.root_id),
        naming_context).success, "Second named duplicate should succeed");
    bool has_first_name = false;
    bool has_second_name = false;
    for (const auto& [id, object] : naming_scene.objects) {
        has_first_name |= object.root.name == "Cube (1)";
        has_second_name |= object.root.name == "Cube (2)";
    }
    passed &= check(has_first_name && has_second_name,
                    "Repeated duplication names should be Cube (1)/(2)");

    SceneResolver model_scene;
    auto model_source = snapshot("model-source", "Imported Model");
    model_source.root.components.emplace_back(
        sentwin::scene::ModelSnapshot{AssetHandle{"model:shared"}});
    model_scene.objects.emplace(model_source.root_id, model_source);
    model_scene.runtime_references.set_owner_references(
        ModelRuntimeReferenceClass::Instance,
        "instance:" + model_source.root_id.value(),
        SceneResolver::runtime_resources());
    EditorCommandContext model_context{
        "project", "model-scene", 1, &model_scene};
    EditorCommandStack model_stack(8);
    model_stack.set_scope("project", "model-scene");
    auto model_command = std::make_unique<DuplicateGameObjectCommand>(
        "project", "model-scene", model_source.root_id);
    DuplicateGameObjectCommand* model_view = model_command.get();
    passed &= check(model_stack.execute(std::move(model_command), model_context).success &&
        model_scene.runtime_references.find({
            ModelRuntimeResourceType::Mesh, "mesh:shared"})
                .instance_references == 2,
        "Model duplicate did not add an independent shared runtime reference");
    model_scene.runtime_references.set_owner_references(
        ModelRuntimeReferenceClass::CacheWarm, "warm:shared",
        SceneResolver::runtime_resources());
    passed &= check(model_stack.undo(model_context).success &&
        model_scene.runtime_references.find({
            ModelRuntimeResourceType::Mesh, "mesh:shared"})
                .instance_references == 1 &&
        model_scene.runtime_references.find({
            ModelRuntimeResourceType::Mesh, "mesh:shared"})
                .cache_warm_references == 1 &&
        model_scene.objects.contains(model_source.root_id) &&
        !model_scene.objects.contains(model_view->duplicate_root_id()),
        "Undo Model duplicate affected the source or kept duplicate references");
    passed &= check(model_stack.redo(model_context).success &&
        model_scene.runtime_references.find({
            ModelRuntimeResourceType::Mesh, "mesh:shared"})
                .instance_references == 2 &&
        model_scene.runtime_references.find({
            ModelRuntimeResourceType::Mesh, "mesh:shared"})
                .cache_warm_references == 1 &&
        std::get<sentwin::scene::ModelSnapshot>(
            model_view->snapshot()->root.components[1]).model_ref.uuid ==
            "model:shared",
        "Redo Model duplicate did not restore UUID-backed shared references");

    // History owns only serialized snapshot data. Clearing it must release the
    // command without changing any Scene/runtime reference ownership.
    const auto references_before_history_clear =
        model_scene.runtime_references.find({
            ModelRuntimeResourceType::Mesh, "mesh:shared"})
            .instance_references;
    model_stack.clear();
    passed &= check(
        model_stack.history_memory_bytes() == 0 &&
            model_scene.runtime_references.find({
                ModelRuntimeResourceType::Mesh, "mesh:shared"})
                .instance_references == references_before_history_clear,
        "Destroying duplicate history retained or mutated runtime resources");

    // A large cloned subtree contributes to the byte budget. Executing a new
    // command after undo destroys the redo snapshot immediately.
    SceneResolver memory_scene;
    auto large = snapshot("large-source", std::string(8192, 'L').c_str());
    memory_scene.objects.emplace(large.root_id, large);
    auto small = snapshot("small-source", "Small");
    memory_scene.objects.emplace(small.root_id, small);
    EditorCommandContext memory_context{
        "project", "memory-scene", 1, &memory_scene};
    EditorCommandStack memory_stack(8);
    memory_stack.set_scope("project", "memory-scene");
    memory_stack.set_history_memory_budget(4096);
    passed &= check(
        memory_stack.execute(
            std::make_unique<DuplicateGameObjectCommand>(
                "project", "memory-scene", large.root_id),
            memory_context).success && memory_stack.undo_count() == 0,
        "Large duplicate snapshot was not charged to the history byte budget");

    memory_stack.set_history_memory_budget(1024 * 1024);
    passed &= check(memory_stack.execute(
        std::make_unique<DuplicateGameObjectCommand>(
            "project", "memory-scene", large.root_id),
        memory_context).success && memory_stack.undo(memory_context).success,
        "Redo snapshot release setup failed");
    const std::size_t redo_snapshot_bytes = memory_stack.history_memory_bytes();
    passed &= check(memory_stack.execute(
        std::make_unique<DuplicateGameObjectCommand>(
            "project", "memory-scene", small.root_id),
        memory_context).success && !memory_stack.can_redo() &&
            memory_stack.history_memory_bytes() < redo_snapshot_bytes,
        "A new duplicate did not immediately release the redo snapshot");

    // Missing snapshot parents degrade to Scene Root; invalid clones and
    // scope changes still fail before mutation.
    SceneResolver parent_loss;
    parent_loss.objects.emplace(parent.root_id, parent);
    parent_loss.objects.emplace(source.root_id, source);
    EditorCommandContext loss_context{"project", "loss-scene", 1, &parent_loss};
    EditorCommandStack loss_stack(8);
    loss_stack.set_scope("project", "loss-scene");
    auto loss_command = std::make_unique<DuplicateGameObjectCommand>(
        "project", "loss-scene", source.root_id);
    DuplicateGameObjectCommand* loss_view = loss_command.get();
    passed &= check(loss_stack.execute(std::move(loss_command), loss_context).success &&
                        loss_stack.undo(loss_context).success,
                    "Parent-loss setup should succeed");
    parent_loss.objects.erase(parent.root_id);
    const auto degraded = loss_stack.redo(loss_context);
    passed &= check(degraded.success && !parent_loss.restored_parent.valid() &&
            parent_loss.objects.contains(loss_view->duplicate_root_id()) &&
            !degraded.diagnostic.empty(),
        "Redo should restore duplicate at Scene Root with degradation info");

    SceneResolver corrupt;
    corrupt.objects.emplace(root.root_id, root);
    corrupt.corrupt_clone = true;
    EditorCommandContext corrupt_context{"project", "corrupt", 1, &corrupt};
    EditorCommandStack corrupt_stack(8);
    corrupt_stack.set_scope("project", "corrupt");
    passed &= check(
        corrupt_stack.execute(
            std::make_unique<DuplicateGameObjectCommand>(
                "project", "corrupt", root.root_id),
            corrupt_context).category == EditorCommandError::InvalidSnapshot &&
            corrupt_stack.undo_count() == 0,
        "A corrupt cloned snapshot must not mutate Scene or enter history");

    EditorCommandContext wrong_project{"other", "scene", 1, &scene};
    DuplicateGameObjectCommand wrong_project_command(
        "project", "scene", source.root_id);
    passed &= check(
        wrong_project_command.execute(wrong_project).category ==
            EditorCommandError::ProjectMismatch,
        "Project scope mismatch should be classified");
    EditorCommandContext wrong_scene{"project", "other", 1, &scene};
    DuplicateGameObjectCommand wrong_scene_command(
        "project", "scene", source.root_id);
    passed &= check(
        wrong_scene_command.execute(wrong_scene).category ==
            EditorCommandError::SceneMismatch,
        "Scene scope mismatch should be classified");
    return passed ? 0 : 1;
}
