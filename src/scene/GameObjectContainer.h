#pragma once

#include "GameObjectHierarchy.h"
#include "GameObjectHierarchyLocation.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

class GameObjectContainer {
public:
    GameObject& create(
        std::string name = "GameObject",
        GameObjectId id = {},
        size_t insertion_index = static_cast<size_t>(-1));
    GameObject* restore(std::string name, GameObjectId id,
        size_t insertion_index = static_cast<size_t>(-1));
    // Restored transforms are already local. The caller updates world matrices after the batch.
    bool attach_restored_child(const GameObjectId& child_id, const GameObjectId& parent_id,
        size_t sibling_index);
    GameObject* find(const GameObjectId& id);
    const GameObject* find(const GameObjectId& id) const;

    GameObject* duplicate(const GameObjectId& id);
    std::string make_unique_duplicate_name(
        const std::string& source_name) const;
    std::string make_unique_game_object_name(
        const std::string& requested_name) const;
    bool remove(const GameObjectId& id);
    bool set_parent(
        const GameObjectId& child_id,
        const GameObjectId& parent_id = {},
        bool keep_world_transform = false);
    bool set_parent_at(
        const GameObjectId& child_id,
        const GameObjectId& parent_id,
        size_t sibling_index);
    std::optional<sentwin::scene::GameObjectHierarchyLocation> location_of(
        const GameObjectId& id) const;
    std::optional<sentwin::scene::GameObjectReparentPlan> plan_reparent(
        const sentwin::scene::GameObjectReparentRequest& request) const;
    std::optional<sentwin::scene::GameObjectReparentPlan> can_reparent(
        const sentwin::scene::GameObjectReparentRequest& request);
    bool apply_reparent(
        const sentwin::scene::GameObjectReparentRequest& request,
        sentwin::scene::GameObjectReparentPlan* applied_plan = nullptr);
    bool active_in_hierarchy(const GameObjectId& id) const;
    size_t index_of(const GameObjectId& id) const;

    void update_world_transforms();
    void clear();
    void swap(GameObjectContainer& other) noexcept {
        objects_.swap(other.objects_);
        hierarchy_.swap(other.hierarchy_);
    }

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
    std::vector<GameObjectId> root_ids() const;
    bool reorder_root(const GameObjectId& id, size_t sibling_index);

    std::vector<std::unique_ptr<GameObject>> objects_;
    GameObjectHierarchy hierarchy_;
};
