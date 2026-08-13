#include "GameObjectContainer.h"

#include <algorithm>
#include <unordered_set>
#include <utility>

GameObject& GameObjectContainer::create(
    std::string name,
    GameObjectId id,
    size_t insertion_index) {
    if (!id.valid() || find(id) != nullptr)
        id = GameObjectId::generate();
    auto object = std::make_unique<GameObject>(
        unique_name(name.empty() ? "GameObject" : name),
        std::move(id));
    GameObject& result = *object;
    if (insertion_index >= objects_.size())
        objects_.push_back(std::move(object));
    else
        objects_.insert(
            objects_.begin() + static_cast<std::ptrdiff_t>(insertion_index),
            std::move(object));
    hierarchy_.register_object(result);
    return result;
}

size_t GameObjectContainer::index_of(const GameObjectId& id) const {
    const auto found = std::find_if(
        objects_.begin(), objects_.end(),
        [&id](const std::unique_ptr<GameObject>& object) {
            return object && object->id() == id;
        });
    return found == objects_.end()
        ? static_cast<size_t>(-1)
        : static_cast<size_t>(std::distance(objects_.begin(), found));
}

GameObject* GameObjectContainer::find(const GameObjectId& id) {
    return hierarchy_.find(id);
}

const GameObject* GameObjectContainer::find(const GameObjectId& id) const {
    return hierarchy_.find(id);
}

GameObject* GameObjectContainer::duplicate(const GameObjectId& id) {
    const GameObject* source = find(id);
    if (source == nullptr) return nullptr;

    std::unique_ptr<GameObject> duplicate = source->clone(
        GameObjectId::generate(),
        unique_name(source->name() + " Copy"));
    GameObject* result = duplicate.get();
    objects_.push_back(std::move(duplicate));
    hierarchy_.register_object(*result);
    if (source->parent_id().valid()) {
        hierarchy_.reparent(
            result->id(),
            source->parent_id(),
            false);
    }
    return result;
}

bool GameObjectContainer::remove(const GameObjectId& id) {
    if (find(id) == nullptr) return false;
    std::vector<GameObjectId> subtree;
    collect_subtree(id, subtree);
    for (auto iterator = subtree.rbegin(); iterator != subtree.rend();
         ++iterator) {
        hierarchy_.unregister_object(*iterator);
        std::erase_if(
            objects_,
            [&iterator](const std::unique_ptr<GameObject>& object) {
                return object->id() == *iterator;
            });
    }
    return true;
}

bool GameObjectContainer::set_parent(
    const GameObjectId& child_id,
    const GameObjectId& parent_id,
    bool keep_world_transform) {
    return hierarchy_.reparent(
        child_id,
        parent_id,
        keep_world_transform);
}

bool GameObjectContainer::active_in_hierarchy(
    const GameObjectId& id) const {
    const GameObject* object = find(id);
    std::unordered_set<GameObjectId> visited;
    while (object != nullptr) {
        if (!visited.insert(object->id()).second) return false;
        if (!object->active()) return false;
        if (!object->parent_id().valid()) return true;
        object = find(object->parent_id());
    }
    return false;
}

void GameObjectContainer::update_world_transforms() {
    hierarchy_.update_world_transforms();
}

void GameObjectContainer::clear() {
    hierarchy_.clear();
    objects_.clear();
}

std::string GameObjectContainer::unique_name(
    const std::string& base_name) const {
    std::string candidate = base_name;
    for (uint32_t suffix = 2; std::any_of(
             objects_.begin(),
             objects_.end(),
             [&candidate](const std::unique_ptr<GameObject>& object) {
                 return object->name() == candidate;
             });
         ++suffix) {
        candidate = base_name + " " + std::to_string(suffix);
    }
    return candidate;
}

void GameObjectContainer::collect_subtree(
    const GameObjectId& id,
    std::vector<GameObjectId>& result) const {
    const GameObject* object = find(id);
    if (object == nullptr) return;
    result.push_back(id);
    for (const GameObjectId& child_id : object->children()) {
        collect_subtree(child_id, result);
    }
}
