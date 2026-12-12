#pragma once

#include "GameObject.h"

#include <glm/glm.hpp>

#include <unordered_map>
#include <unordered_set>

class GameObjectHierarchy {
public:
    bool register_object(GameObject& object);
    bool unregister_object(const GameObjectId& id);
    void clear() { objects_.clear(); }
    void swap(GameObjectHierarchy& other) noexcept { objects_.swap(other.objects_); }

    GameObject* find(const GameObjectId& id);
    const GameObject* find(const GameObjectId& id) const;

    bool reparent(
        const GameObjectId& child_id,
        const GameObjectId& parent_id = {},
        bool keep_world_transform = false);
    bool can_reparent(
        const GameObjectId& child_id,
        const GameObjectId& parent_id = {},
        bool keep_world_transform = false);
    bool would_create_cycle(
        const GameObjectId& child_id,
        const GameObjectId& parent_id) const;

    void update_world_transforms();
    size_t size() const { return objects_.size(); }

private:
    void update_subtree(
        GameObject& object,
        const glm::mat4& parent_world,
        std::unordered_set<GameObjectId>& visited);

    std::unordered_map<GameObjectId, GameObject*> objects_;
};
