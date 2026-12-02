#include "../../src/editor/CreateGameObjectCommand.h"
#include "../../src/editor/EditorCommandStack.h"
#include "../../src/editor/HierarchyCreatePolicy.h"
#include "../../src/editor/HierarchyPrefabSavePolicy.h"

#include <iostream>
#include <memory>
#include <tuple>
#include <unordered_map>

namespace {

class CreateResolver final :
    public sentwin::editor::ICreateGameObjectCommandTargetResolver {
public:
    sentwin::editor::EditorCommandResult restore_game_object(
        const GameObjectSnapshot& snapshot) override {
        if (objects.contains(snapshot.id))
            return sentwin::editor::EditorCommandResult::failed("duplicate ID");
        if (snapshot.parent_id.valid() && !objects.contains(snapshot.parent_id))
            return sentwin::editor::EditorCommandResult::failed("missing parent");
        objects.emplace(snapshot.id, snapshot);
        return sentwin::editor::EditorCommandResult::ok();
    }

    sentwin::editor::EditorCommandResult remove_created_game_object(
        const GameObjectId& id,
        GameObjectSnapshot& removed) override {
        const auto found = objects.find(id);
        if (found == objects.end())
            return sentwin::editor::EditorCommandResult::failed("missing object");
        removed = found->second;
        objects.erase(found);
        return sentwin::editor::EditorCommandResult::ok();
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
    if (kind == GameObjectSnapshotKind::UICanvas)
        result.ui_canvas = sentwin::runtime::ui::UiCanvasData{};
    if (kind == GameObjectSnapshotKind::UIEmpty)
        result.ui_rect = sentwin::runtime::ui::UiRectData{};
    if (kind == GameObjectSnapshotKind::UIImage) {
        result.ui_rect = sentwin::runtime::ui::UiRectData{};
        result.ui_image = sentwin::runtime::ui::UiImageData{};
        result.ui_image->texture_ref.uuid = "missing-texture";
    }
    if (kind == GameObjectSnapshotKind::UIText) {
        result.ui_rect = sentwin::runtime::ui::UiRectData{};
        result.ui_text = sentwin::runtime::ui::UiTextData{};
        result.ui_text->font_ref.uuid = "missing-font";
    }
    if (kind == GameObjectSnapshotKind::UIButton) {
        result.ui_rect = sentwin::runtime::ui::UiRectData{};
        result.ui_image = sentwin::runtime::ui::UiImageData{};
        result.ui_button = sentwin::runtime::ui::UiButtonData{};
        auto child = GameObjectSnapshot{};
        child.id = GameObjectId::from_string("button-text-stable");
        child.parent_id = result.id;
        child.name = "Text";
        child.kind = GameObjectSnapshotKind::UIText;
        child.ui_rect = sentwin::runtime::ui::UiRectData{};
        child.ui_text = sentwin::runtime::ui::UiTextData{};
        result.children.push_back(std::move(child));
    }
    return result;
}

} // namespace

int main() {
    using namespace sentwin::editor;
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
            std::tuple{"model", "Model", GameObjectSnapshotKind::Model},
            std::tuple{"canvas", "Canvas", GameObjectSnapshotKind::UICanvas},
            std::tuple{"ui-empty", "UI Object", GameObjectSnapshotKind::UIEmpty},
            std::tuple{"ui-image", "Image", GameObjectSnapshotKind::UIImage},
            std::tuple{"ui-text", "Text", GameObjectSnapshotKind::UIText},
            std::tuple{"ui-button", "Button", GameObjectSnapshotKind::UIButton}}) {
        GameObjectSnapshot value = snapshot(id, name, kind);
        if (kind == GameObjectSnapshotKind::Model) {
            value.parent_id = parent.id;
            value.name = "地形 1009";
            value.insertion_index = 1;
            value.sibling_index = 1;
        }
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
            passed &= check(stack.undo(context).success && !resolver.objects.contains(model_id) &&
                stack.redo(context).success && resolver.objects.contains(model_id),
                "Model drop must be one undoable creation with stable Redo ID");
            const auto& restored=resolver.objects.at(model_id);
            passed &= check(restored.parent_id==parent.id && restored.insertion_index==1 && restored.sibling_index==1 &&
                restored.model && restored.model->model_ref.uuid=="model-artifact-uuid" &&
                restored.transform.position==value.transform.position && restored.name=="地形 1009",
                "Model drop Undo/Redo lost UUID, parent, placement or UTF-8 name");
        }
        if (kind == GameObjectSnapshotKind::UICanvas ||
            kind == GameObjectSnapshotKind::UIEmpty) {
            const auto& restored = resolver.objects.at(value.id);
            passed &= check(kind == GameObjectSnapshotKind::UICanvas
                ? restored.ui_canvas.has_value() : restored.ui_rect.has_value(),
                "UI create snapshot lost its component data");
        }
        if (kind == GameObjectSnapshotKind::UIButton) {
            const auto& restored = resolver.objects.at(value.id);
            passed &= check(restored.ui_button.has_value() &&
                restored.ui_image.has_value() && restored.ui_rect.has_value() &&
                restored.children.size() == 1 && restored.children[0].ui_text.has_value(),
                "Button create snapshot lost its graphics or Text child");
        }
        if (value.ui_rect) {
            passed &= check(stack.undo(context).success && !resolver.objects.contains(value.id) &&
                stack.redo(context).success && resolver.objects.contains(value.id),
                "UI Create command Undo/Redo did not preserve stable identity");
            const auto& restored = resolver.objects.at(value.id);
            if (value.ui_image && !value.ui_image->texture_ref.uuid.empty())
                passed &= check(restored.ui_image->texture_ref.uuid == "missing-texture", "UI Undo lost Missing Texture UUID");
            if (value.ui_text)
                passed &= check(restored.ui_text->font_ref.uuid == "missing-font", "UI Undo lost Missing Font UUID");
        }
    }

    stack.set_scope("project", "other-scene");
    passed &= check(!stack.can_undo(),
        "Scene switch should clear Create history");

    // Hierarchy context identity is independent of the current selection.
    const EditorCommandScope hierarchy_scope{"project", "hierarchy-scene", 7};
    const auto background = hierarchy_create_target(
        hierarchy_scope, HierarchyCreateRegion::Background, parent.id);
    const auto child_target = hierarchy_create_target(
        hierarchy_scope, HierarchyCreateRegion::ObjectRow, parent.id);
    passed &= check(!background.parent_id.valid() &&
        child_target.parent_id == parent.id,
        "Background creation inherited the selected row as Parent");
    passed &= check(!hierarchy_background_context_requested(true, true) &&
        hierarchy_background_context_requested(true, false) &&
        !hierarchy_background_context_requested(false, false),
        "One right click opened both Hierarchy context menus");
    passed &= check(validate_hierarchy_create_target(
        child_target, hierarchy_scope,
        [&](const GameObjectId& id) { return resolver.game_object_exists(id); }).success,
        "Existing row Parent was rejected");
    passed &= check(!validate_hierarchy_create_target(
        child_target, {"project", "other-scene", 8},
        [&](const GameObjectId& id) { return resolver.game_object_exists(id); }).success,
        "Stale Scene context was accepted");
    passed &= check(!validate_hierarchy_create_target(
        child_target, hierarchy_scope,
        [](const GameObjectId&) { return false; }).success,
        "Deleted Parent was accepted");

    const auto prefab_save = hierarchy_prefab_save_request(
        hierarchy_scope, parent.id);
    resolver.selection = GameObjectId::from_string("different-selection");
    passed &= check(prefab_save.object_id == parent.id,
        "Save as Prefab used the previous Hierarchy selection instead of the right-click row");
    passed &= check(validate_hierarchy_prefab_save_request(
        prefab_save, hierarchy_scope, true,
        [&](const GameObjectId& id) { return resolver.game_object_exists(id); }).success,
        "Valid Hierarchy Prefab save target was rejected");
    const auto edit_disabled = validate_hierarchy_prefab_save_request(
        prefab_save, hierarchy_scope, false,
        [&](const GameObjectId& id) { return resolver.game_object_exists(id); });
    passed &= check(edit_disabled.category == EditorCommandStatus::Cancelled,
        "Play Mode did not disable Save as Prefab");
    passed &= check(!validate_hierarchy_prefab_save_request(
        prefab_save, {"project", "switched-scene", 8}, true,
        [&](const GameObjectId& id) { return resolver.game_object_exists(id); }).success,
        "Save as Prefab accepted a stale Scene scope");
    passed &= check(!validate_hierarchy_prefab_save_request(
        prefab_save, hierarchy_scope, true,
        [](const GameObjectId&) { return false; }).success,
        "Save as Prefab accepted a deleted right-click target");

    CreateResolver hierarchy_resolver;
    EditorCommandContext hierarchy_context{
        "project", "hierarchy-scene", 7, &hierarchy_resolver};
    EditorCommandStack hierarchy_stack(16);
    hierarchy_stack.set_scope("project", "hierarchy-scene");
    const auto empty_root = snapshot(
        "root-from-empty", "GameObject", GameObjectSnapshotKind::Empty,
        background.parent_id);
    passed &= check(hierarchy_stack.execute(
        std::make_unique<CreateGameObjectCommand>(
            "hierarchy-scene", empty_root), hierarchy_context).success &&
        !hierarchy_resolver.objects.at(empty_root.id).parent_id.valid(),
        "Empty Scene background did not create a Scene Root object");
    hierarchy_resolver.selection = empty_root.id;
    for (const auto [id, kind, primitive] : {
            std::tuple{"empty-child", GameObjectSnapshotKind::Empty,
                PrimitiveMeshType::Cube},
            std::tuple{"cube-child", GameObjectSnapshotKind::Primitive,
                PrimitiveMeshType::Cube},
            std::tuple{"quad-child", GameObjectSnapshotKind::Primitive,
                PrimitiveMeshType::Quad},
            std::tuple{"camera-child", GameObjectSnapshotKind::Camera,
                PrimitiveMeshType::Cube},
            std::tuple{"light-child", GameObjectSnapshotKind::DirectionalLight,
                PrimitiveMeshType::Cube},
            std::tuple{"canvas-child", GameObjectSnapshotKind::UICanvas,
                PrimitiveMeshType::Cube},
            std::tuple{"ui-child", GameObjectSnapshotKind::UIEmpty,
                PrimitiveMeshType::Cube},
            std::tuple{"image-child", GameObjectSnapshotKind::UIImage,
                PrimitiveMeshType::Cube}}) {
        auto value = snapshot(id, id, kind, empty_root.id);
        if (value.primitive) value.primitive->type = primitive;
        const auto stable_id = value.id;
        passed &= check(hierarchy_stack.execute(
            std::make_unique<CreateGameObjectCommand>(
                "hierarchy-scene", value, empty_root.id),
            hierarchy_context).success &&
            hierarchy_resolver.objects.at(stable_id).parent_id == empty_root.id,
            "Hierarchy child kind lost its explicit Parent");
        passed &= check(hierarchy_stack.undo(hierarchy_context).success &&
            !hierarchy_resolver.objects.contains(stable_id) &&
            hierarchy_stack.redo(hierarchy_context).success &&
            hierarchy_resolver.objects.at(stable_id).id == stable_id &&
            hierarchy_resolver.objects.at(stable_id).parent_id == empty_root.id,
            "Hierarchy child Undo/Redo changed stable ID or Parent");
    }
    auto selected_background = snapshot(
        "root-with-selection", "Cube", GameObjectSnapshotKind::Primitive,
        background.parent_id);
    passed &= check(hierarchy_stack.execute(
        std::make_unique<CreateGameObjectCommand>(
            "hierarchy-scene", selected_background, empty_root.id),
        hierarchy_context).success &&
        !hierarchy_resolver.objects.at(selected_background.id).parent_id.valid(),
        "Background create used the selected GameObject as Parent");
    passed &= check(hierarchy_stack.undo(hierarchy_context).success &&
        !hierarchy_resolver.objects.contains(selected_background.id) &&
        hierarchy_stack.redo(hierarchy_context).success &&
        hierarchy_resolver.objects.at(selected_background.id).id ==
            selected_background.id &&
        !hierarchy_resolver.objects.at(selected_background.id).parent_id.valid(),
        "Background create Undo/Redo did not preserve its Root ID");
    return passed ? 0 : 1;
}
