#pragma once

#include "../../scene/Scene.h"
#include "../../scene/UICanvasComponent.h"

#include <algorithm>
#include <vector>

namespace sentwin::runtime::ui {

struct UICanvasEntry {
    GameObjectId game_object_id;
    UiCanvasData data;
};

// Values only: no Scene/Component pointer survives collection. The renderer
// can consume this later without touching the model SceneRenderData path.
inline std::vector<UICanvasEntry> collect_active_canvases(const Scene& scene) {
    std::vector<UICanvasEntry> result;
    for (const auto& object : scene.game_objects()) {
        if (!object || !scene.game_object_active_in_hierarchy(object->id())) continue;
        const auto* canvas = object->component<UICanvasComponent>();
        if (canvas && canvas->data().enabled)
            result.push_back({object->id(), canvas->data()});
    }
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
        if (a.data.sort_order != b.data.sort_order)
            return a.data.sort_order < b.data.sort_order;
        return a.game_object_id < b.game_object_id;
    });
    return result;
}

} // namespace sentwin::runtime::ui
