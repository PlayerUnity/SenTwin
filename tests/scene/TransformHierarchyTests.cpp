#include "../../src/scene/GameObjectHierarchy.h"
#include "../../src/scene/TransformComponent.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <iostream>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

bool near(float left, float right) {
    return std::abs(left - right) < 0.001f;
}

bool near(const glm::vec3& left, const glm::vec3& right) {
    return near(left.x, right.x) &&
        near(left.y, right.y) &&
        near(left.z, right.z);
}

} // namespace

int main() {
    bool passed = true;
    GameObject root("Root");
    GameObject parent("Parent");
    GameObject child("Child");
    TransformComponent* root_transform =
        root.add_component<TransformComponent>();
    TransformComponent* parent_transform =
        parent.add_component<TransformComponent>();
    TransformComponent* child_transform =
        child.add_component<TransformComponent>();
    root_transform->local_position() = glm::vec3(10.0f, 0.0f, 0.0f);
    parent_transform->local_position() = glm::vec3(0.0f, 2.0f, 0.0f);
    child_transform->local_position() = glm::vec3(0.0f, 0.0f, 3.0f);

    GameObjectHierarchy hierarchy;
    passed &= require(
        hierarchy.register_object(root) &&
        hierarchy.register_object(parent) &&
        hierarchy.register_object(child),
        "Hierarchy registration failed");
    passed &= require(
        hierarchy.reparent(parent.id(), root.id()) &&
        hierarchy.reparent(child.id(), parent.id()),
        "Hierarchy reparent failed");
    hierarchy.update_world_transforms();
    passed &= require(
        near(root_transform->world_position(), glm::vec3(10.0f, 0.0f, 0.0f)) &&
        near(parent_transform->world_position(), glm::vec3(10.0f, 2.0f, 0.0f)) &&
        near(child_transform->world_position(), glm::vec3(10.0f, 2.0f, 3.0f)),
        "Parent/child World Transform propagation failed");

    const uint64_t root_local_generation =
        root_transform->local_generation();
    const uint64_t root_world_generation =
        root_transform->world_generation();
    const uint64_t child_local_generation =
        child_transform->local_generation();
    const uint64_t child_world_generation =
        child_transform->world_generation();
    hierarchy.update_world_transforms();
    passed &= require(
        root_transform->local_generation() == root_local_generation &&
        root_transform->world_generation() == root_world_generation &&
        child_transform->world_generation() == child_world_generation &&
        !root_transform->local_dirty() &&
        !root_transform->world_dirty(),
        "Stable Transform unexpectedly changed Dirty or Generation");

    root_transform->local_position().x = 20.0f;
    hierarchy.update_world_transforms();
    passed &= require(
        near(child_transform->world_position(), glm::vec3(20.0f, 2.0f, 3.0f)),
        "Ancestor Transform change did not propagate");
    passed &= require(
        root_transform->local_generation() == root_local_generation + 1 &&
        root_transform->world_generation() == root_world_generation + 1 &&
        child_transform->local_generation() == child_local_generation &&
        child_transform->world_generation() == child_world_generation + 1,
        "Transform Dirty propagation or Generation update is invalid");
    passed &= require(
        hierarchy.would_create_cycle(root.id(), child.id()) &&
        !hierarchy.reparent(root.id(), child.id()),
        "Hierarchy accepted an indirect cycle");
    passed &= require(
        root.parent_id() == GameObjectId{} &&
        parent.parent_id() == root.id() &&
        child.parent_id() == parent.id(),
        "Rejected cycle modified the hierarchy");

    const glm::vec3 child_world_before = child_transform->world_position();
    passed &= require(
        hierarchy.reparent(child.id(), root.id(), true),
        "Keep World reparent failed");
    passed &= require(
        near(child_transform->world_position(), child_world_before),
        "Keep World reparent changed World Transform");
    passed &= require(
        near(child_transform->local_position(), glm::vec3(0.0f, 2.0f, 3.0f)),
        "Keep World reparent did not rebuild Local Transform");

    passed &= require(
        hierarchy.reparent(child.id(), {}, true),
        "Keep World unparent failed");
    passed &= require(
        !child.parent_id().valid() &&
        near(child_transform->world_position(), child_world_before) &&
        near(child_transform->local_position(), child_world_before),
        "Keep World unparent did not preserve Transform");

    passed &= require(
        hierarchy.reparent(child.id(), parent.id(), false),
        "Local-preserving reparent failed");
    passed &= require(
        near(child_transform->local_position(), child_world_before) &&
        !near(child_transform->world_position(), child_world_before),
        "Reparent without Keep World unexpectedly changed Local Transform");

    return passed ? 0 : 1;
}
