#include "../../src/scene/GameObject.h"

#include <iostream>
#include <string>
#include <unordered_set>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

class TestComponent final : public Component {
public:
    explicit TestComponent(int value)
        : Component(ComponentType::Custom),
          value(value) {
    }

    int value = 0;
};

class CameraTestComponent final : public Component {
public:
    CameraTestComponent() : Component(ComponentType::Camera) {}
};

} // namespace

int main() {
    bool passed = true;

    const GameObjectId first_id = GameObjectId::generate();
    const GameObjectId second_id = GameObjectId::generate();
    passed &= require(first_id.valid(), "Generated GameObjectId is invalid");
    passed &= require(first_id != second_id, "Generated GameObjectIds collided");
    passed &= require(
        GameObjectId::from_string(first_id.value()) == first_id,
        "GameObjectId did not survive string persistence");
    std::unordered_set<GameObjectId> ids{first_id, second_id};
    passed &= require(ids.contains(first_id), "GameObjectId hashing failed");

    GameObject parent("Factory", first_id);
    GameObject child("Machine", second_id);
    passed &= require(
        parent.name() == "Factory" && parent.active(),
        "GameObject defaults are incorrect");
    parent.set_name("Factory Root");
    parent.set_active(false);
    passed &= require(
        parent.name() == "Factory Root" && !parent.active(),
        "GameObject Name or Active mutation failed");

    passed &= require(
        child.set_parent_id(parent.id()) &&
        parent.add_child_id(child.id()),
        "GameObject parent/child relationship could not be stored");
    passed &= require(
        child.parent_id() == parent.id() &&
        parent.children().size() == 1 &&
        parent.children().front() == child.id(),
        "GameObject parent/child relationship is incorrect");
    passed &= require(
        !parent.add_child_id(child.id()),
        "GameObject accepted a duplicate child");
    passed &= require(
        !parent.set_parent_id(parent.id()) &&
        !parent.add_child_id(parent.id()),
        "GameObject accepted a direct self relationship");
    passed &= require(
        parent.remove_child_id(child.id()) &&
        parent.children().empty(),
        "GameObject child removal failed");
    child.clear_parent();
    passed &= require(
        !child.parent_id().valid(),
        "GameObject parent clearing failed");

    TestComponent* test_component = parent.add_component<TestComponent>(42);
    passed &= require(
        test_component != nullptr &&
        parent.component_count() == 1 &&
        parent.has_component(ComponentType::Custom),
        "GameObject component insertion failed");
    passed &= require(
        parent.component(ComponentType::Custom) == test_component &&
        parent.component<TestComponent>() == test_component &&
        parent.component<TestComponent>()->value == 42,
        "GameObject component query failed");
    passed &= require(
        parent.add_component<TestComponent>(7) == nullptr,
        "GameObject accepted a duplicate ComponentType");
    passed &= require(
        parent.component<CameraTestComponent>() == nullptr,
        "Typed component query returned the wrong type");
    passed &= require(
        parent.remove_component(ComponentType::Custom) &&
        !parent.has_component(ComponentType::Custom),
        "GameObject component removal failed");

    return passed ? 0 : 1;
}
