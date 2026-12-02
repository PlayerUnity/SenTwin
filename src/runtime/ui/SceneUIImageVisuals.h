#pragma once

#include "UIDrawCommand.h"
#include "../../scene/Scene.h"
#include "../../scene/UIImageComponent.h"
#include "../../scene/UIButtonComponent.h"
#include "../../scene/UIRectComponent.h"
#include "../../scene/UIInputFieldComponent.h"
#include <span>
#include <unordered_map>

namespace sentwin::runtime::ui {

// Values only; layout entries remain the authority for Canvas/ancestor Active,
// clipping and order. No Scene or Component address crosses into GPU work.
inline std::vector<UiSolidRectVisual> capture_scene_ui_image_visuals(
    const Scene& scene,
    std::span<const UiButtonPresentation> button_presentation = {}) {
    std::vector<UiSolidRectVisual> visuals;
    std::unordered_map<GameObjectId,
        std::pair<GameObjectId, const UIButtonComponent*>> button_by_graphic;
    for (const auto& owner : scene.game_objects()) {
        if (!owner) continue;
        const auto* button = owner->component<UIButtonComponent>();
        if (!button) continue;
        const auto graphic_id = button->data().target_graphic_id.valid()
            ? button->data().target_graphic_id : owner->id();
        button_by_graphic.try_emplace(graphic_id, owner->id(), button);
    }
    for (const auto& object : scene.game_objects()) {
        if (!object || !scene.game_object_active_in_hierarchy(object->id()) ||
            object->component<UIRectComponent>() == nullptr) continue;
        if (const auto* field = object->component<UIInputFieldComponent>(); field && field->data().enabled) {
            auto color = field->data().background_color;
            if (!field->data().interactable) color.a *= 0.5f;
            // A transparent field still needs an explicit hit rectangle. The
            // render producer keeps zero-alpha backgrounds out of GPU draws.
            visuals.push_back({object->id(), color, 0, {}, false, true, true});
        }
        const auto* image = object->component<UIImageComponent>();
        if (!image || !image->data().enabled) continue;
        auto color = image->data().color;
        color.a *= image->data().opacity;
        if (const auto it = button_by_graphic.find(object->id());
            it != button_by_graphic.end()) {
            const auto* button = it->second.second;
            auto state = (!button->data().enabled || !button->data().interactable)
                ? UiButtonVisualState::Disabled : UiButtonVisualState::Normal;
            if (state != UiButtonVisualState::Disabled) {
                for (const auto& presentation : button_presentation)
                    if (presentation.button_id == it->second.first) {
                        state = presentation.state;
                        break;
                    }
            }
            const auto& tint = button->data().state_colors[static_cast<std::size_t>(state)];
            color.r *= tint.r; color.g *= tint.g; color.b *= tint.b; color.a *= tint.a;
        }
        if (color.a > 0.0f)
            visuals.push_back({object->id(), color, 0,
                image->data().texture_ref,
                image->data().maintain_aspect,
                image->data().raycast_target, true});
    }
    return visuals;
}

} // namespace sentwin::runtime::ui
