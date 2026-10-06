#pragma once

#include "UITextLayout.h"
#include "../../scene/Scene.h"
#include "../../scene/UITextComponent.h"
#include "../../scene/UIRectComponent.h"

namespace nexus::runtime::ui {

inline std::vector<UiTextVisual> capture_scene_ui_text_visuals(const Scene& scene) {
    std::vector<UiTextVisual> out;
    for (const auto& object : scene.game_objects()) {
        if (!object || !scene.game_object_active_in_hierarchy(object->id()) ||
            !object->component<UIRectComponent>()) continue;
        if (const auto* text = object->component<UITextComponent>();
            text && text->data().enabled)
            out.push_back({object->id(), text->data()});
    }
    return out;
}

} // namespace nexus::runtime::ui
