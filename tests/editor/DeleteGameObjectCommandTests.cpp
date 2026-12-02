#include "../../src/editor/DeleteGameObjectCommand.h"
#include "../../src/editor/EditorCommandStack.h"

#include <iostream>
#include <memory>
#include <unordered_map>

// The command test isolates command semantics from Scene implementation. The
// real validator is covered by the snapshot suite; this test fixture accepts
// the well-formed value snapshots constructed below.
namespace sentwin::scene {
SnapshotResult validate_snapshot(const GameObjectSubtreeSnapshot& snapshot) {
    if (!snapshot.root_id.valid() || snapshot.root.id != snapshot.root_id)
        return SnapshotResult::failed("invalid snapshot");
    return SnapshotResult::ok();
}
SnapshotResult validate_snapshot_for_restore(
    const GameObjectSubtreeSnapshot& snapshot,
    const std::function<bool(const GameObjectId&)>& id_exists) {
    auto result = validate_snapshot(snapshot);
    if (!result.success) return result;
    std::function<SnapshotResult(const GameObjectSubtreeNodeSnapshot&)> visit =
        [&](const auto& node) {
            if (id_exists(node.id))
                return SnapshotResult::failed("stable ID conflict");
            for (const auto& child : node.children) {
                auto child_result = visit(child);
                if (!child_result.success) return child_result;
            }
            return SnapshotResult::ok();
        };
    return visit(snapshot.root);
}
std::size_t estimate_memory_bytes(
    const GameObjectSubtreeSnapshot& snapshot) noexcept {
    std::function<std::size_t(const GameObjectSubtreeNodeSnapshot&)> bytes =
        [&](const auto& node) {
            std::size_t result = sizeof(node) + node.name.capacity() +
                node.components.capacity() * sizeof(ComponentSnapshot) +
                node.children.capacity() * sizeof(GameObjectSubtreeNodeSnapshot);
            for (const auto& child : node.children) result += bytes(child);
            return result;
        };
    return sizeof(snapshot) + bytes(snapshot.root);
}
}

namespace {
using sentwin::scene::GameObjectSubtreeSnapshot;

class SceneResolver final :
    public sentwin::editor::IDeleteGameObjectCommandTargetResolver {
public:
    std::optional<GameObjectSubtreeSnapshot> capture_delete_subtree(
        const GameObjectId& id, std::string* error) const override {
        const auto found = objects.find(id);
        if (found != objects.end()) return found->second;
        if (error) *error = "target missing";
        return std::nullopt;
    }
    sentwin::editor::EditorCommandResult delete_scene_subtree(
        const GameObjectId& id) override {
        if (!objects.erase(id))
            return sentwin::editor::EditorCommandResult::failed("target missing");
        return sentwin::editor::EditorCommandResult::ok();
    }
    sentwin::editor::EditorCommandResult restore_delete_subtree(
        const GameObjectSubtreeSnapshot& snapshot,
        const GameObjectId& parent_id,
        std::size_t sibling_index) override {
        if (parent_id.valid() && !objects.contains(parent_id))
            return sentwin::editor::EditorCommandResult::failed("parent missing");
        if (objects.contains(snapshot.root_id))
            return sentwin::editor::EditorCommandResult::failed("duplicate ID");
        restored_parent = parent_id;
        restored_index = sibling_index;
        objects.emplace(snapshot.root_id, snapshot);
        return sentwin::editor::EditorCommandResult::ok();
    }
    bool scene_game_object_exists(const GameObjectId& id) const override {
        return objects.contains(id);
    }
    sentwin::editor::DeleteGameObjectSelectionSnapshot
    capture_delete_selection() const override { return selection; }
    void apply_delete_selection(
        const sentwin::editor::DeleteGameObjectSelectionSnapshot& value,
        bool restore) override {
        selection = value;
        selection_restored = restore;
        if (!restore) {
            std::erase(selection.selected_ids, value.primary_id);
            selection.primary_id = {};
            selection.model_node_object_id.reset();
        }
    }
    void mark_delete_scene_modified() override { ++revision; }

    std::unordered_map<GameObjectId, GameObjectSubtreeSnapshot> objects;
    GameObjectId restored_parent;
    std::size_t restored_index = 0;
    sentwin::editor::DeleteGameObjectSelectionSnapshot selection;
    bool selection_restored = false;
    uint64_t revision = 0;
};

GameObjectSubtreeSnapshot snapshot(
    const char* id, const char* name, const GameObjectId& parent = {},
    std::size_t index = 0) {
    GameObjectSubtreeSnapshot value;
    value.root_id = GameObjectId::from_string(id);
    value.original_parent_id = parent;
    value.original_sibling_index = index;
    value.root.id = value.root_id;
    value.root.parent_id = parent;
    value.root.name = name;
    value.root.components.emplace_back(
        sentwin::scene::TransformSnapshot{});
    return value;
}

bool check(bool value, const char* message) {
    if (value) return true;
    std::cerr << "FAILED: " << message << '\n';
    return false;
}
}

int main() {
    using namespace sentwin::editor;
    bool passed = true;
    SceneResolver scene;
    const auto parent = snapshot("parent", "Parent");
    auto cube = snapshot("cube", "Cube", parent.root_id, 2);
    auto child = snapshot("child", "Child", cube.root_id, 0).root;
    cube.root.children.push_back(child);
    scene.objects.emplace(parent.root_id, parent);
    scene.objects.emplace(cube.root_id, cube);
    scene.selection.selected_ids = {cube.root_id};
    scene.selection.primary_id = cube.root_id;
    scene.selection.model_node_object_id = cube.root_id;
    scene.selection.model_node_index = 3;

    EditorCommandContext context{"project", "scene", 1, &scene};
    EditorCommandStack stack(16);
    stack.set_scope("project", "scene");
    passed &= check(stack.execute(
        std::make_unique<DeleteGameObjectCommand>("scene", cube.root_id),
        context).success, "Cube deletion should execute");
    passed &= check(!scene.objects.contains(cube.root_id),
        "Execute should remove the complete subtree root");
    passed &= check(scene.selection.selected_ids.empty() &&
        !scene.selection.model_node_object_id && scene.revision == 1,
        "Execute should clear deleted selection and advance revision");
    passed &= check(stack.undo(context).success,
        "Undo should restore the captured subtree");
    const auto& restored = scene.objects.at(cube.root_id);
    passed &= check(restored.root.children.size() == 1 &&
        restored.root.children.front().id == child.id,
        "Undo should retain the complete child subtree and stable IDs");
    passed &= check(scene.restored_parent == parent.root_id &&
        scene.restored_index == 2,
        "Undo should restore the original parent and sibling position");
    passed &= check(scene.selection_restored &&
        scene.selection.primary_id == cube.root_id &&
        scene.selection.model_node_object_id == cube.root_id &&
        scene.revision == 2,
        "Undo should restore GameObject/ModelNode selection and revision");
    passed &= check(stack.redo(context).success &&
        !scene.objects.contains(cube.root_id),
        "Redo should delete the same stable GameObject again");
    passed &= check(scene.selection.selected_ids.empty() &&
        scene.revision == 3,
        "Redo should clear selection and advance revision again");

    // Snapshot bytes participate in the shared history memory budget.
    SceneResolver memory_scene;
    auto large_a = snapshot("large-a", "Large A");
    auto large_b = snapshot("large-b", "Large B");
    for (int i = 0; i < 64; ++i) {
        auto child_a = snapshot(
            ("large-a-child-" + std::to_string(i)).c_str(),
            "Large Child A").root;
        child_a.parent_id = large_a.root_id;
        large_a.root.children.push_back(std::move(child_a));
        auto child_b = snapshot(
            ("large-b-child-" + std::to_string(i)).c_str(),
            "Large Child B").root;
        child_b.parent_id = large_b.root_id;
        large_b.root.children.push_back(std::move(child_b));
    }
    memory_scene.objects.emplace(large_a.root_id, large_a);
    memory_scene.objects.emplace(large_b.root_id, large_b);
    EditorCommandContext memory_context{
        "project", "scene", 1, &memory_scene};
    EditorCommandStack memory_stack(16);
    memory_stack.set_scope("project", "scene");
    passed &= check(memory_stack.execute(
        std::make_unique<DeleteGameObjectCommand>("scene", large_a.root_id),
        memory_context).success, "First large delete should succeed");
    const std::size_t one_snapshot_bytes =
        memory_stack.history_memory_bytes();
    memory_stack.set_history_memory_budget(one_snapshot_bytes + 1);
    passed &= check(memory_stack.execute(
        std::make_unique<DeleteGameObjectCommand>("scene", large_b.root_id),
        memory_context).success && memory_stack.undo_count() == 1 &&
        memory_stack.history_memory_bytes() <= one_snapshot_bytes + 1,
        "Memory budget should evict the oldest large snapshot");

    passed &= check(!stack.execute(
        std::make_unique<DeleteGameObjectCommand>(
            "scene", GameObjectId::from_string("missing")), context).success,
        "A missing target should fail safely");
    DeleteGameObjectCommand classified_missing(
        "scene", GameObjectId::from_string("missing-classified"));
    passed &= check(
        classified_missing.execute(context).category ==
            EditorCommandError::TargetMissing,
        "Missing target should return TargetMissing classification");
    passed &= check(stack.undo_count() == 1,
        "A failed delete must not enter history");

    scene.objects.emplace(cube.root_id, cube);
    EditorCommandContext wrong_scene{"project", "other", 2, &scene};
    passed &= check(!stack.execute(
        std::make_unique<DeleteGameObjectCommand>("scene", cube.root_id),
        wrong_scene).success && scene.objects.contains(cube.root_id),
        "Scene scope mismatch must fail before mutating Scene");
    passed &= check(stack.execute(
        std::make_unique<DeleteGameObjectCommand>("scene", cube.root_id),
        wrong_scene).category == EditorCommandError::SceneMismatch,
        "Scene mismatch should have an explicit classification");

    EditorCommandContext wrong_project{"other-project", "scene", 2, &scene};
    passed &= check(stack.execute(
        std::make_unique<DeleteGameObjectCommand>("scene", cube.root_id),
        wrong_project).category == EditorCommandError::ProjectMismatch,
        "Project mismatch should have an explicit classification");

    // Snapshot restore degrades to Scene Root if the original Parent vanished.
    EditorCommandStack parent_loss(16);
    parent_loss.set_scope("project", "scene");
    passed &= check(parent_loss.execute(
        std::make_unique<DeleteGameObjectCommand>("scene", cube.root_id),
        context).success, "Parent-loss setup delete should succeed");
    scene.objects.erase(parent.root_id);
    const auto degraded = parent_loss.undo(context);
    passed &= check(degraded.success && !scene.restored_parent.valid() &&
        scene.objects.contains(cube.root_id) && !degraded.diagnostic.empty(),
        "Undo should restore at Scene Root and report Parent degradation");

    return passed ? 0 : 1;
}
