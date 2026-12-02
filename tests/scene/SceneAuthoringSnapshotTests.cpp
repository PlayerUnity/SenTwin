#include "scene/SceneAuthoringSnapshot.h"
#include "scene/UICanvasComponent.h"
#include "scene/UIRectComponent.h"
#include "scene/UIImageComponent.h"

#include "scene/CameraComponent.h"
#include "scene/DirectionalLightComponent.h"
#include "scene/MeshRendererComponent.h"
#include "scene/ModelComponent.h"
#include "scene/Scene.h"
#include "editor/EditorPlaySessionSnapshot.h"

#include <iostream>

namespace {

class UnsupportedPersistentComponent final : public Component {
public:
    UnsupportedPersistentComponent() : Component(ComponentType::Custom) {}
};

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

const sentwin::scene::SceneAuthoringGameObjectSnapshot* find_object(
    const sentwin::scene::SceneAuthoringSnapshot& snapshot,
    const GameObjectId& id) {
    for (const auto& object : snapshot.game_objects)
        if (object.id == id) return &object;
    return nullptr;
}

} // namespace

int main() {
    using namespace sentwin::scene;
    bool passed = true;

    Scene scene;
    scene.clear();
    GameObject& parent = scene.create_game_object("Parent");
    parent.add_component<TransformComponent>();
    const GameObjectId parent_id = parent.id();
    GameObject& child = scene.create_game_object("Child");
    child.add_component<TransformComponent>();
    const GameObjectId child_id = child.id();
    passed &= require(scene.set_game_object_parent_at(
        child_id, parent_id, 0), "Could not build test hierarchy");

    GameObject& composite = scene.create_game_object("Composite");
    const GameObjectId composite_id = composite.id();
    composite.add_component<TransformComponent>();
    auto* mesh = composite.add_component<MeshRendererComponent>();
    mesh->mesh().handle.uuid = "mesh-uuid";
    mesh->material_ref().handle.uuid = "material-uuid";
    composite.add_component<ModelComponent>(
        AssetHandle{"model-uuid"}, nullptr);
    composite.add_component<CameraComponent>(61.0f, 0.2f, 500.0f);
    composite.add_component<DirectionalLightComponent>(
        glm::vec3(0.4f, 0.5f, 0.6f), 2.0f);
    auto* canvas = composite.add_component<UICanvasComponent>();
    auto canvas_data = canvas->data();
    canvas_data.sort_order = 17;
    canvas->set_data(canvas_data);
    composite.add_component<UIRectComponent>();
    auto* image = composite.add_component<UIImageComponent>();
    auto image_data = image->data();
    image_data.color = {0.2f, 0.3f, 0.4f, 0.7f};
    image_data.opacity = 0.6f;
    image->set_data(image_data);
    scene.notify_component_changed(composite_id, ComponentType::Camera,
        ComponentPropertyChangeImpact::Camera);
    scene.notify_component_changed(composite_id,
        ComponentType::DirectionalLight,
        ComponentPropertyChangeImpact::Lighting);

    SceneAuthoringSnapshot snapshot;
    const auto capture = capture_authoring_snapshot(scene, snapshot);
    passed &= require(capture.success(), capture.diagnostic.c_str());
    passed &= require(snapshot.game_objects.size() == 3,
        "Snapshot did not capture every GameObject");
    const auto* child_snapshot = find_object(snapshot, child_id);
    passed &= require(child_snapshot &&
            child_snapshot->parent_id == parent_id &&
            child_snapshot->sibling_index == 0,
        "Snapshot did not preserve hierarchy location");
    const auto* composite_snapshot = find_object(snapshot, composite_id);
    passed &= require(composite_snapshot &&
            composite_snapshot->components.size() == 8,
        "Snapshot did not capture the complete Component set");
    bool captured_canvas = false;
    bool captured_image = false;
    if (composite_snapshot) {
        for (const auto& component : composite_snapshot->components) {
            if (const auto* value = std::get_if<UICanvasSnapshot>(&component))
                captured_canvas = value->data.sort_order == 17;
            if (const auto* value = std::get_if<UIImageSnapshot>(&component))
                captured_image = value->data.opacity == 0.6f;
        }
    }
    passed &= require(captured_canvas && captured_image,
        "Play authoring snapshot did not preserve UI Canvas/Image settings");
    passed &= require(
        snapshot.configuration.active_camera_id == composite_id &&
            snapshot.configuration.directional_light_id == composite_id,
        "Snapshot did not preserve Camera/Light selection identity");
    passed &= require(validate_authoring_snapshot(snapshot).success(),
        "Captured SceneAuthoringSnapshot did not validate");
    passed &= require(estimate_snapshot_bytes(snapshot) > sizeof(snapshot),
        "SceneAuthoringSnapshot memory estimate ignored owned data");

    bool found_mesh_uuid = false;
    bool found_model_uuid = false;
    for (const auto& component : composite_snapshot->components) {
        if (const auto* value = std::get_if<MeshRendererSnapshot>(&component))
            found_mesh_uuid = value->mesh_ref.uuid == "mesh-uuid" &&
                value->material_ref.uuid == "material-uuid";
        if (const auto* value = std::get_if<ModelSnapshot>(&component))
            found_model_uuid = value->model_ref.uuid == "model-uuid";
    }
    passed &= require(found_mesh_uuid && found_model_uuid,
        "Snapshot did not preserve resource UUID identity");

    SceneAuthoringSnapshot duplicate = snapshot;
    duplicate.game_objects.push_back(duplicate.game_objects.front());
    passed &= require(
        validate_authoring_snapshot(duplicate).status ==
            SceneAuthoringSnapshotStatus::DuplicateStableId,
        "Duplicate stable GameObjectId was accepted");

    SceneAuthoringSnapshot missing_parent = snapshot;
    missing_parent.game_objects.front().parent_id =
        GameObjectId::from_string("missing-parent");
    passed &= require(
        validate_authoring_snapshot(missing_parent).status ==
            SceneAuthoringSnapshotStatus::ParentMissing,
        "Missing ParentId was accepted");

    SceneAuthoringSnapshot damaged_component = snapshot;
    damaged_component.game_objects.front().components.clear();
    passed &= require(
        validate_authoring_snapshot(damaged_component).status ==
            SceneAuthoringSnapshotStatus::InvalidComponent,
        "GameObject without Transform snapshot was accepted");

    sentwin::editor::EditorPlaySessionSnapshot session;
    session.authoring_scene = snapshot;
    session.authoring_identity = {
        sentwin::editor::SceneIdentity{"scene-document:test"},
        sentwin::editor::AuthoringScopeGeneration{7}};
    session.selection.selected_ids = {child_id};
    session.selection.primary_id = child_id;
    session.revision = {4, 3, 5, 9};
    passed &= require(
        session.authoring_scene.game_objects.size() == 3 &&
            session.selection.primary_id == child_id &&
            session.authoring_identity.valid(),
        "EditorPlaySessionSnapshot did not keep Editor state separate");

    Scene unsupported_scene;
    unsupported_scene.clear();
    GameObject& unsupported =
        unsupported_scene.create_game_object("Unsupported");
    unsupported.add_component<TransformComponent>();
    unsupported.add_component<UnsupportedPersistentComponent>();
    SceneAuthoringSnapshot unchanged_on_failure;
    unchanged_on_failure.version = 77;
    const auto unsupported_capture = capture_authoring_snapshot(
        unsupported_scene, unchanged_on_failure);
    passed &= require(
        unsupported_capture.status ==
            SceneAuthoringSnapshotStatus::UnsupportedComponent &&
            unchanged_on_failure.version == 77 &&
            unchanged_on_failure.game_objects.empty(),
        "Unsupported Component was silently omitted or partially published");

    return passed ? 0 : 1;
}
