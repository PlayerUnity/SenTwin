#pragma once

#include "GameObjectHierarchy.h"

#include <memory>
#include <string>
#include <vector>

class GameObjectContainer {
public:
    GameObject& create(
        std::string name = "GameObject",
        GameObjectId id = {},
        size_t insertion_index = static_cast<size_t>(-1));
    GameObject* find(const GameObjectId& id);
    const GameObject* find(const GameObjectId& id) const;

    GameObject* duplicate(const GameObjectId& id);
    bool remove(const GameObjectId& id);
    bool set_parent(
        const GameObjectId& child_id,
        const GameObjectId& parent_id = {},
        bool keep_world_transform = false);
    bool active_in_hierarchy(const GameObjectId& id) const;
    size_t index_of(const GameObjectId& id) const;

    void update_world_transforms();
    void clear();

    size_t size() const { return objects_.size(); }
    const std::vector<std::unique_ptr<GameObject>>& objects() const {
        return objects_;
    }
    GameObjectHierarchy& hierarchy() { return hierarchy_; }
    const GameObjectHierarchy& hierarchy() const { return hierarchy_; }

private:
    std::string unique_name(const std::string& base_name) const;
    void collect_subtree(
        const GameObjectId& id,
        std::vector<GameObjectId>& result) const;

    std::vector<std::unique_ptr<GameObject>> objects_;
    GameObjectHierarchy hierarchy_;
};
