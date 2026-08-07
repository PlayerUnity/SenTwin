#include "GameObjectHierarchy.h"

#include "TransformComponent.h"

#include <cmath>
#include <utility>

namespace {

bool decompose_transform(const glm::mat4& matrix, Transform& transform) {
    return transform.set_from_matrix(matrix);
}

} // namespace

bool GameObjectHierarchy::register_object(GameObject& object) {
    if (!object.id().valid() || objects_.contains(object.id())) return false;
    objects_.emplace(object.id(), &object);
    return true;
}

bool GameObjectHierarchy::unregister_object(const GameObjectId& id) {
    GameObject* object = find(id);
    if (object == nullptr) return false;

    if (GameObject* parent = find(object->parent_id())) {
        parent->remove_child_id(id);
    }
    for (const GameObjectId& child_id : object->children()) {
        if (GameObject* child = find(child_id)) child->clear_parent();
    }
    objects_.erase(id);
    return true;
}

GameObject* GameObjectHierarchy::find(const GameObjectId& id) {
    const auto found = objects_.find(id);
    return found == objects_.end() ? nullptr : found->second;
}

const GameObject* GameObjectHierarchy::find(const GameObjectId& id) const {
    const auto found = objects_.find(id);
    return found == objects_.end() ? nullptr : found->second;
}

bool GameObjectHierarchy::would_create_cycle(
    const GameObjectId& child_id,
    const GameObjectId& parent_id) const {
    if (!child_id.valid() || !parent_id.valid()) return false;
    if (child_id == parent_id) return true;

    std::unordered_set<GameObjectId> visited;
    GameObjectId current = parent_id;
    while (current.valid() && visited.insert(current).second) {
        if (current == child_id) return true;
        const GameObject* object = find(current);
        if (object == nullptr) break;
        current = object->parent_id();
    }
    return false;
}

bool GameObjectHierarchy::reparent(
    const GameObjectId& child_id,
    const GameObjectId& parent_id,
    bool keep_world_transform) {
    GameObject* child = find(child_id);
    GameObject* new_parent =
        parent_id.valid() ? find(parent_id) : nullptr;
    if (child == nullptr || (parent_id.valid() && new_parent == nullptr) ||
        would_create_cycle(child_id, parent_id)) {
        return false;
    }
    if (child->parent_id() == parent_id) return true;

    update_world_transforms();
    TransformComponent* child_transform =
        child->component<TransformComponent>();
    const glm::mat4 previous_world = child_transform
        ? child_transform->world_transform()
        : glm::mat4(1.0f);
    Transform rebuilt_local_transform;
    bool has_rebuilt_local_transform = false;
    if (keep_world_transform && child_transform != nullptr) {
        glm::mat4 parent_world(1.0f);
        if (new_parent != nullptr) {
            if (const TransformComponent* parent_transform =
                    new_parent->component<TransformComponent>()) {
                parent_world = parent_transform->world_transform();
            }
        }
        if (std::abs(glm::determinant(parent_world)) < 1.0e-7f) {
            return false;
        }
        rebuilt_local_transform = child_transform->local_transform();
        if (!decompose_transform(
                glm::inverse(parent_world) * previous_world,
                rebuilt_local_transform)) {
            return false;
        }
        has_rebuilt_local_transform = true;
    }

    if (GameObject* old_parent = find(child->parent_id())) {
        old_parent->remove_child_id(child_id);
    }
    if (new_parent != nullptr) new_parent->add_child_id(child_id);
    if (new_parent != nullptr) {
        child->set_parent_id(parent_id);
    } else {
        child->clear_parent();
    }

    if (has_rebuilt_local_transform) {
        child_transform->local_transform() =
            std::move(rebuilt_local_transform);
    }

    update_world_transforms();
    return true;
}

void GameObjectHierarchy::update_world_transforms() {
    std::unordered_set<GameObjectId> visited;
    for (const auto& [id, object] : objects_) {
        (void)id;
        if (object == nullptr || find(object->parent_id()) != nullptr) continue;
        update_subtree(*object, glm::mat4(1.0f), visited);
    }
    // Keep malformed or externally-mutated hierarchies deterministic instead
    // of recursing forever. Valid relationships are enforced by reparent().
    for (const auto& [id, object] : objects_) {
        if (object != nullptr && !visited.contains(id)) {
            update_subtree(*object, glm::mat4(1.0f), visited);
        }
    }
}

void GameObjectHierarchy::update_subtree(
    GameObject& object,
    const glm::mat4& parent_world,
    std::unordered_set<GameObjectId>& visited) {
    if (!visited.insert(object.id()).second) return;

    glm::mat4 object_world = parent_world;
    if (TransformComponent* transform =
            object.component<TransformComponent>()) {
        transform->refresh_local_transform();
        object_world = parent_world *
            static_cast<const TransformComponent&>(*transform)
                .local_transform().matrix();
        transform->set_world_transform(object_world);
    }
    for (const GameObjectId& child_id : object.children()) {
        if (GameObject* child = find(child_id)) {
            update_subtree(*child, object_world, visited);
        }
    }
}
