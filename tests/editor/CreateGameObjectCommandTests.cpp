#include "../../src/editor/CreateGameObjectCommand.h"
#include "../../src/editor/EditorCommandStack.h"

#include <iostream>
#include <memory>
#include <tuple>
#include <unordered_map>

namespace {

class CreateResolver final :
    public nexus::editor::ICreateGameObjectCommandTargetResolver {
public:
    nexus::editor::EditorCommandResult restore_game_object(
        const GameObjectSnapshot& snapshot) override {
        if (objects.contains(snapshot.id))
            return nexus::editor::EditorCommandResult::failed("duplicate ID");
        if (snapshot.parent_id.valid() && !objects.contains(snapshot.parent_id))
            return nexus::editor::EditorCommandResult::failed("missing parent");
        objects.emplace(snapshot.id, snapshot);
        return nexus::editor::EditorCommandResult::ok();
    }

    nexus::editor::EditorCommandResult remove_created_game_object(
        const GameObjectId& id,
        GameObjectSnapshot& removed) override {
        const auto found = objects.find(id);
        if (found == objects.end())
            return nexus::editor::EditorCommandResult::failed("missing object");
        removed = found->second;
        objects.erase(found);
        return nexus::editor::EditorCommandResult::ok();
    }

    bool game_object_exists(const GameObjectId& id) const override {
        return objects.contains(id);
    }

    void select_game_object_after_command(const GameObjectId& id) override {
        selection = id;
    }

    std::unordered_map<GameObjectId, GameObjectSnapshot> objects;
    GameObjectId selection;
};

bool check(bool value, const char* message) {
    if (value) return true;
    std::cerr << "FAILED: " << message << '\n';
    return false;
}

GameObjectSnapshot snapshot(
    const char* id,
    const char* name,
    GameObjectSnapshotKind kind,
    const GameObjectId& parent = {}) {
    GameObjectSnapshot result;
    result.id = GameObjectId::from_string(id);
    result.parent_id = parent;
    result.insertion_index = 3;
    result.name = name;
    result.active = false;
    result.transform.position = {1.0f, 2.0f, 3.0f};
    result.kind = kind;
    if (kind == GameObjectSnapshotKind::Primitive)
        result.primitive = PrimitiveComponentSnapshot{};
    if (kind == GameObjectSnapshotKind::Camera)
        result.camera = CameraComponentSnapshot{};
    if (kind == GameObjectSnapshotKind::DirectionalLight)
        result.directional_light = DirectionalLightComponentSnapshot{};
    if (kind == GameObjectSnapshotKind::Model)
        result.model = ModelComponentSnapshot{
            AssetHandle{"model-artifact-uuid"}};
    return result;
}

} // namespace

int main() {
    using namespace nexus::editor;
    bool passed = true;
    CreateResolver resolver;
    GameObjectSnapshot parent = snapshot(
        "parent", "Factory", GameObjectSnapshotKind::Empty);
    resolver.objects.emplace(parent.id, parent);
    resolver.selection = parent.id;

    EditorCommandContext context{
        "project", "scene", 1, &resolver};
    EditorCommandStack stack(16);
    stack.set_scope("project", "scene");

    GameObjectSnapshot cube = snapshot(
        "cube-stable", "Cube", GameObjectSnapshotKind::Primitive,
        parent.id);
    const GameObjectId cube_id = cube.id;
    passed &= check(stack.execute(
        std::make_unique<CreateGameObjectCommand>(
            "scene", cube, parent.id), context).success,
        "Create command should create a primitive");
    passed &= check(resolver.objects.contains(cube_id),
        "Created object should exist");
    passed &= check(resolver.objects[cube_id].parent_id == parent.id,
        "Created object should retain its parent");
    passed &= check(resolver.selection == cube_id,
        "Created object should become selected");

    // A child added after creation belongs to the complete created subtree.
    GameObjectSnapshot child = snapshot(
        "child-stable", "Child", GameObjectSnapshotKind::Empty, cube_id);
    resolver.objects[cube_id].children.push_back(child);
    passed &= check(stack.undo(context).success,
        "Undo create should remove the created subtree");
    passed &= check(!resolver.objects.contains(cube_id),
        "Undo should remove the root object");
    passed &= check(resolver.selection == parent.id,
        "Undo should restore previous selection");
    passed &= check(stack.redo(context).success,
        "Redo create should restore the object");
    passed &= check(resolver.objects.contains(cube_id) &&
        resolver.objects[cube_id].id == cube_id,
        "Redo must reuse the original stable GameObjectId");
    passed &= check(resolver.objects[cube_id].children.size() == 1 &&
        resolver.objects[cube_id].children.front().id == child.id,
        "Redo should restore the complete captured subtree");
    passed &= check(resolver.selection == cube_id,
        "Redo should select the recreated object");

    // All supported creation kinds share the same command implementation.
    for (const auto [id, name, kind] : {
            std::tuple{"empty", "GameObject", GameObjectSnapshotKind::Empty},
            std::tuple{"quad", "Quad", GameObjectSnapshotKind::Primitive},
            std::tuple{"camera", "Camera", GameObjectSnapshotKind::Camera},
            std::tuple{"light", "Directional Light",
                GameObjectSnapshotKind::DirectionalLight},
            std::tuple{"model", "Model", GameObjectSnapshotKind::Model}}) {
        GameObjectSnapshot value = snapshot(id, name, kind);
        if (std::string(id) == "quad")
            value.primitive->type = PrimitiveMeshType::Quad;
        passed &= check(stack.execute(
            std::make_unique<CreateGameObjectCommand>(
                "scene", value), context).success,
            "Every GameObject kind should use CreateGameObjectCommand");
        if (kind == GameObjectSnapshotKind::Model) {
            const GameObjectId model_id = GameObjectId::from_string(id);
            passed &= check(resolver.objects[model_id].model.has_value() &&
                resolver.objects[model_id].model->model_ref.uuid ==
                    "model-artifact-uuid",
                "Model creation should retain only the persistent Model UUID");
        }
    }

    stack.set_scope("project", "other-scene");
    passed &= check(!stack.can_undo(),
        "Scene switch should clear Create history");
    return passed ? 0 : 1;
}
