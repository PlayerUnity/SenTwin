#include "../../src/scene/GameObjectContainer.h"
#include "../../src/scene/CameraComponent.h"
#include "../../src/scene/DirectionalLightComponent.h"
#include "../../src/scene/MeshRendererComponent.h"
#include "../../src/scene/TransformComponent.h"

#include <cmath>
#include <iostream>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

bool near(const glm::vec3& left, const glm::vec3& right) {
    return glm::length(left - right) < 0.001f;
}

bool near(const glm::mat4& left, const glm::mat4& right) {
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row)
            if (std::abs(left[column][row] - right[column][row]) > 0.001f)
                return false;
    return true;
}

} // namespace

int main() {
    bool passed = true;
    GameObjectContainer container;
    GameObject& root = container.create("Machine");
    GameObject& child = container.create("Part");
    GameObject& second_machine = container.create("Machine");
    GameObject& duplicate_id_object =
        container.create("Duplicate Id", root.id());
    passed &= require(
        root.name() == "Machine" &&
        second_machine.name() == "Machine (1)" &&
        duplicate_id_object.id() != root.id(),
        "Container did not generate unique names");

    TransformComponent* root_transform =
        root.add_component<TransformComponent>();
    TransformComponent* child_transform =
        child.add_component<TransformComponent>();
    MeshRef mesh_ref;
    mesh_ref.handle.uuid = "mesh:cube";
    MaterialRef material_ref;
    material_ref.handle.uuid = "material:default";
    MeshRendererComponent* renderer =
        child.add_component<MeshRendererComponent>(
            mesh_ref,
            material_ref,
            Material{});
    CameraComponent* camera =
        root.add_component<CameraComponent>(60.0f, 0.25f, 5000.0f);
    DirectionalLightComponent* light =
        second_machine.add_component<DirectionalLightComponent>(
            glm::vec3(0.5f, 0.75f, 1.0f), 2.5f);
    passed &= require(
        camera != nullptr &&
        camera->type() == ComponentType::Camera &&
        std::abs(camera->field_of_view_degrees() - 60.0f) < 0.001f &&
        light != nullptr &&
        light->type() == ComponentType::DirectionalLight &&
        near(light->color(), glm::vec3(0.5f, 0.75f, 1.0f)) &&
        std::abs(light->intensity() - 2.5f) < 0.001f,
        "Camera/DirectionalLight component data is invalid");
    std::unique_ptr<Component> camera_copy = camera->clone();
    std::unique_ptr<Component> light_copy = light->clone();
    const CameraComponent* copied_camera =
        static_cast<const CameraComponent*>(camera_copy.get());
    const DirectionalLightComponent* copied_light =
        static_cast<const DirectionalLightComponent*>(light_copy.get());
    passed &= require(
        copied_camera != camera &&
        std::abs(copied_camera->far_plane() - 5000.0f) < 0.001f &&
        copied_light != light &&
        std::abs(copied_light->intensity() - 2.5f) < 0.001f,
        "Camera/DirectionalLight components did not clone independently");
    root_transform->local_position() = glm::vec3(5.0f, 0.0f, 0.0f);
    child_transform->local_position() = glm::vec3(0.0f, 2.0f, 0.0f);
    passed &= require(
        container.set_parent(child.id(), root.id()),
        "Container could not parent GameObjects");
    container.update_world_transforms();
    passed &= require(
        near(child_transform->world_position(), glm::vec3(5.0f, 2.0f, 0.0f)),
        "Container hierarchy did not update World Transform");

    GameObject* duplicate = container.duplicate(child.id());
    passed &= require(
        duplicate != nullptr &&
        duplicate->id() != child.id() &&
        duplicate->name() == "Part (1)" &&
        duplicate->parent_id() == root.id(),
        "Container duplication did not preserve identity-independent state");
    GameObject* second_duplicate = container.duplicate(child.id());
    passed &= require(
        second_duplicate != nullptr &&
            second_duplicate->name() == "Part (2)",
        "Repeated duplication did not use the unified numbered name");
    GameObject* duplicate_of_duplicate = container.duplicate(duplicate->id());
    passed &= require(
        duplicate_of_duplicate != nullptr &&
            duplicate_of_duplicate->name() == "Part (3)",
        "Duplicating a numbered name should advance its suffix");
    GameObjectContainer naming_container;
    GameObject& first_cube = naming_container.create("Cube");
    GameObject& second_cube = naming_container.create("Cube");
    GameObject& third_cube = naming_container.create("Cube");
    passed &= require(
        first_cube.name() == "Cube" &&
            second_cube.name() == "Cube (1)" &&
            third_cube.name() == "Cube (2)" &&
            naming_container.make_unique_duplicate_name("Cube (1)") == "Cube (3)" &&
            naming_container.make_unique_duplicate_name("Cube(2)") == "Cube (3)",
        "Create and clipboard naming should share Unity-style suffixes");
    TransformComponent* duplicate_transform =
        duplicate->component<TransformComponent>();
    passed &= require(
        duplicate_transform != nullptr &&
        duplicate_transform != child_transform &&
        near(
            duplicate_transform->local_position(),
            child_transform->local_position()),
        "Container duplication did not clone TransformComponent");
    MeshRendererComponent* duplicate_renderer =
        duplicate->component<MeshRendererComponent>();
    passed &= require(
        renderer != nullptr &&
        duplicate_renderer != nullptr &&
        duplicate_renderer != renderer &&
        duplicate_renderer->mesh().handle.uuid == "mesh:cube" &&
        duplicate_renderer->material_ref().handle.uuid ==
            "material:default",
        "MeshRendererComponent did not preserve MeshRef/MaterialRef");
    duplicate_transform->local_position().y = 4.0f;
    container.update_world_transforms();
    passed &= require(
        near(child_transform->world_position(), glm::vec3(5.0f, 2.0f, 0.0f)) &&
        near(duplicate_transform->world_position(), glm::vec3(5.0f, 4.0f, 0.0f)),
        "Duplicated component state is not independent");

    const GameObjectId root_id = root.id();
    const GameObjectId child_id = child.id();
    const GameObjectId duplicate_id = duplicate->id();
    passed &= require(
        container.remove(root_id),
        "Container could not remove a GameObject subtree");
    passed &= require(
        container.find(root_id) == nullptr &&
        container.find(child_id) == nullptr &&
        container.find(duplicate_id) == nullptr &&
        container.size() == 2,
        "Container left descendants behind after recursive removal");

    GameObjectContainer positions;
    GameObject& root_a = positions.create("Root A");
    GameObject& root_b = positions.create("Root B");
    GameObject& child_a = positions.create("Child A");
    GameObject& child_b = positions.create("Child B");
    GameObject& empty_parent = positions.create("Empty Parent");
    passed &= require(
        positions.set_parent_at(child_a.id(), root_a.id(), 0) &&
            positions.set_parent_at(child_b.id(), root_a.id(), 1),
        "Hierarchy location setup failed");

    const auto root_location = positions.location_of(root_b.id());
    const auto child_location = positions.location_of(child_b.id());
    passed &= require(
        root_location && !root_location->parent_id.valid() &&
            root_location->sibling_index == 1 && child_location &&
            child_location->parent_id == root_a.id() &&
            child_location->sibling_index == 1,
        "Root or child hierarchy location was incorrect");

    using sentwin::scene::GameObjectReparentKind;
    const auto same_parent = positions.plan_reparent(
        {child_a.id(), root_a.id(), 99, false});
    passed &= require(
        same_parent &&
            same_parent->kind ==
                GameObjectReparentKind::ReorderWithinParent &&
            same_parent->target.sibling_index == 1 &&
            positions.apply_reparent(same_parent->request) &&
            root_a.children()[1] == child_a.id(),
        "Same-parent removal/clamp indexing was incorrect");

    const auto unchanged = positions.plan_reparent(
        {child_a.id(), root_a.id(), 99, true});
    passed &= require(
        unchanged && unchanged->kind == GameObjectReparentKind::NoChange &&
            unchanged->target.sibling_index == 1,
        "No-change request was not normalized correctly");

    const auto into_empty = positions.plan_reparent(
        {child_a.id(), empty_parent.id(), 42, false});
    passed &= require(
        into_empty &&
            into_empty->kind == GameObjectReparentKind::CrossParent &&
            into_empty->target.sibling_index == 0 &&
            positions.apply_reparent(into_empty->request) &&
            empty_parent.children().size() == 1 &&
            empty_parent.children()[0] == child_a.id(),
        "Cross-parent insertion into empty Children was incorrect");

    const auto move_to_root = positions.plan_reparent(
        {child_a.id(), {}, 1, false});
    passed &= require(
        move_to_root &&
            move_to_root->kind == GameObjectReparentKind::MoveToRoot &&
            positions.apply_reparent(move_to_root->request),
        "Move-to-root request was not classified or applied");
    const auto moved_root_location = positions.location_of(child_a.id());
    passed &= require(
        moved_root_location && !moved_root_location->parent_id.valid() &&
            moved_root_location->sibling_index == 1,
        "Explicit root ordering was not preserved");

    // Keep Local changes world space, while Keep World rebuilds a valid TRS
    // including rotation and negative/non-uniform scale.
    GameObjectContainer transforms;
    GameObject& transform_parent = transforms.create("Transform Parent");
    GameObject& transform_child = transforms.create("Transform Child");
    auto* parent_tr = transform_parent.add_component<TransformComponent>();
    auto* child_tr = transform_child.add_component<TransformComponent>();
    parent_tr->local_transform().position = glm::vec3(3.0f, -2.0f, 1.0f);
    parent_tr->local_transform().set_euler_degrees(glm::vec3(0, 35, 0));
    parent_tr->local_transform().scale = glm::vec3(-2.0f);
    child_tr->local_transform().position = glm::vec3(1.0f, 2.0f, 3.0f);
    child_tr->local_transform().set_euler_degrees(glm::vec3(15, 25, 5));
    child_tr->local_transform().scale = glm::vec3(-1.0f, 2.0f, 0.5f);
    transforms.update_world_transforms();
    const glm::mat4 original_world = child_tr->world_transform();
    const Transform original_local = child_tr->local_transform();
    passed &= require(
        transforms.apply_reparent({
            transform_child.id(), transform_parent.id(), 0, false}) &&
            near(child_tr->local_transform().matrix(), original_local.matrix()) &&
            !near(child_tr->world_transform(), original_world),
        "Keep Local reparent did not preserve Local Transform");
    passed &= require(
        transforms.apply_reparent({
            transform_child.id(), {}, 0, true}) &&
            near(child_tr->world_transform(),
                 parent_tr->world_transform() * original_local.matrix()),
        "Keep World reparent did not preserve rotated negative-scale world TRS");

    // A rotated non-uniform parent can require shear. The TRS-only component
    // must reject that request without changing hierarchy or transforms.
    GameObject& shear_parent = transforms.create("Shear Parent");
    auto* shear_parent_tr =
        shear_parent.add_component<TransformComponent>();
    shear_parent_tr->local_transform().set_euler_degrees(
        glm::vec3(20.0f, 30.0f, 10.0f));
    shear_parent_tr->local_transform().scale =
        glm::vec3(2.0f, 1.0f, 0.5f);
    transforms.update_world_transforms();
    const GameObjectId parent_before = transform_child.parent_id();
    const Transform local_before = child_tr->local_transform();
    const glm::mat4 world_before = child_tr->world_transform();
    passed &= require(
        !transforms.apply_reparent({
            transform_child.id(), shear_parent.id(), 0, true}) &&
            transform_child.parent_id() == parent_before &&
            near(child_tr->local_transform().matrix(), local_before.matrix()) &&
            near(child_tr->world_transform(), world_before),
        "Unsafe matrix decomposition partially modified hierarchy or Transform");
    passed &= require(
        !transforms.can_reparent({
            transform_child.id(), shear_parent.id(), 0, true}),
        "Keep World preflight accepted an unsafe matrix decomposition");
    passed &= require(
        !transforms.plan_reparent({
            transform_child.id(), GameObjectId::from_string("other-scene"),
            0, false}) &&
            !transforms.plan_reparent({
                shear_parent.id(), shear_parent.id(), 0, false}),
        "Invalid/cross-Scene parent or self-parent request was accepted");
    passed &= require(
        !positions.plan_reparent({root_a.id(), child_b.id(), 0, false}) &&
            !root_a.parent_id().valid() && child_b.parent_id() == root_a.id(),
        "Descendant cycle rejection modified the hierarchy");

    container.clear();
    passed &= require(
        container.size() == 0,
        "Container clear failed");
    return passed ? 0 : 1;
}
