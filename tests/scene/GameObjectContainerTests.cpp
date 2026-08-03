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
        second_machine.name() == "Machine 2" &&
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
        duplicate->name() == "Part Copy" &&
        duplicate->parent_id() == root.id(),
        "Container duplication did not preserve identity-independent state");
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

    container.clear();
    passed &= require(
        container.size() == 0,
        "Container clear failed");
    return passed ? 0 : 1;
}
