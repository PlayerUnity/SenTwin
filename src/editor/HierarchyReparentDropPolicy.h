#pragma once

#include "../scene/GameObjectHierarchyLocation.h"

#include <algorithm>
#include <optional>

namespace sentwin::editor {

enum class HierarchyReparentDropZone { Above, Onto, Below, RootEnd };

inline std::optional<sentwin::scene::GameObjectReparentRequest>
make_hierarchy_reparent_request(
    const GameObjectId& dragged_id,
    const sentwin::scene::GameObjectHierarchyLocation& dragged_location,
    const GameObjectId& target_id,
    const sentwin::scene::GameObjectHierarchyLocation& target_location,
    std::size_t target_child_count,
    std::size_t root_count,
    HierarchyReparentDropZone zone,
    bool keep_world_transform = true) {
    if (!dragged_id.valid()) return std::nullopt;
    sentwin::scene::GameObjectReparentRequest request;
    request.object_id = dragged_id;
    request.keep_world_transform = keep_world_transform;
    if (zone == HierarchyReparentDropZone::RootEnd) {
        request.target_sibling_index = root_count;
        return request;
    }
    if (!target_id.valid()) return std::nullopt;
    if (zone == HierarchyReparentDropZone::Onto) {
        request.target_parent_id = target_id;
        request.target_sibling_index = target_child_count;
        return request;
    }
    request.target_parent_id = target_location.parent_id;
    std::size_t index = target_location.sibling_index +
        (zone == HierarchyReparentDropZone::Below ? 1u : 0u);
    if (dragged_location.parent_id == target_location.parent_id &&
        dragged_location.sibling_index < target_location.sibling_index) {
        --index;
    }
    request.target_sibling_index = index;
    return request;
}

} // namespace sentwin::editor
