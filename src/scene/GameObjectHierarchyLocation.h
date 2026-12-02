#pragma once

#include "GameObjectId.h"

#include <cstddef>

namespace sentwin::scene {

// SiblingIndex is always the final zero-based position among objects with the
// same ParentId. An invalid ParentId denotes the ordered Scene Root list.
struct GameObjectHierarchyLocation {
    GameObjectId parent_id;
    std::size_t sibling_index = 0;

    friend bool operator==(
        const GameObjectHierarchyLocation&,
        const GameObjectHierarchyLocation&) = default;
};

struct GameObjectReparentRequest {
    GameObjectId object_id;
    GameObjectId target_parent_id;
    std::size_t target_sibling_index = 0;
    bool keep_world_transform = false;
};

enum class GameObjectReparentKind {
    NoChange,
    ReorderWithinParent,
    CrossParent,
    MoveToRoot,
};

struct GameObjectReparentPlan {
    GameObjectReparentRequest request;
    GameObjectHierarchyLocation source;
    GameObjectHierarchyLocation target;
    GameObjectReparentKind kind = GameObjectReparentKind::NoChange;
};

} // namespace sentwin::scene
