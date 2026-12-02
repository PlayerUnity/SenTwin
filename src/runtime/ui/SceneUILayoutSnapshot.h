#pragma once

#include "UIRuntimeLayoutSystem.h"
#include "../../scene/Scene.h"
#include "../../scene/UICanvasComponent.h"
#include "../../scene/UIRectComponent.h"

#include <unordered_map>

namespace sentwin::runtime::ui {

// Capture only values and stable IDs. This adapter does not create a second UI
// object tree and does not retain a Scene or Component address.
inline UiLayoutSceneSnapshot capture_scene_ui_layout_snapshot(
    const Scene& scene, std::string project_uuid,
    std::string scene_identity, std::uint64_t scene_generation) {
    UiLayoutSceneSnapshot result;
    result.project_uuid = std::move(project_uuid);
    result.scene_identity = std::move(scene_identity);
    result.scene_generation = scene_generation;
    result.nodes.reserve(scene.game_objects().size());
    std::unordered_map<GameObjectId, std::size_t> sibling_indices;
    sibling_indices.reserve(scene.game_objects().size());
    std::size_t root_index = 0;
    for (const auto& object : scene.game_objects()) {
        if (!object) continue;
        if (!object->parent_id().valid())
            sibling_indices.emplace(object->id(), root_index++);
        for (std::size_t i = 0; i < object->children().size(); ++i)
            sibling_indices.insert_or_assign(object->children()[i], i);
    }
    for (const auto& object : scene.game_objects()) {
        if (!object) continue;
        UiLayoutNodeSnapshot node;
        node.id = object->id();
        node.parent_id = object->parent_id();
        node.sibling_index = sibling_indices.contains(node.id)
            ? sibling_indices.at(node.id) : 0;
        node.active = object->active();
        if (const auto* canvas = object->component<UICanvasComponent>())
            node.canvas = canvas->data();
        if (const auto* rect = object->component<UIRectComponent>())
            node.rect = rect->data();
        result.nodes.push_back(std::move(node));
    }
    return result;
}

} // namespace sentwin::runtime::ui
