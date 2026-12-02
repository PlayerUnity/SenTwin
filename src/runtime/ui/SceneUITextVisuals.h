#pragma once

#include "UITextLayout.h"
#include "../../scene/Scene.h"
#include "../../scene/UITextComponent.h"
#include "../../scene/UIRectComponent.h"
#include "../../scene/UIInputFieldComponent.h"

namespace sentwin::runtime::ui {

inline std::vector<UiTextVisual> capture_scene_ui_text_visuals(const Scene& scene, bool runtime_state = true) {
    std::vector<UiTextVisual> out;
    for (const auto& object : scene.game_objects()) {
        if (!object || !scene.game_object_active_in_hierarchy(object->id()) ||
            !object->component<UIRectComponent>()) continue;
        if (const auto* text = object->component<UITextComponent>();
            text && text->data().enabled)
            out.push_back({object->id(), text->data()});
        if (const auto* field = object->component<UIInputFieldComponent>(); field && field->data().enabled) {
            const auto& config = field->data();
            UiTextVisual visual;
            visual.game_object_id = object->id();
            visual.data.utf8_text = config.password ? "" : config.initial_text;
            bool placeholder = visual.data.utf8_text.empty();
            bool focused = false;
            std::size_t caret = 0;
            std::size_t anchor = 0;
            if (runtime_state) visual.input_component_identity = field->instance_identity();
            if (runtime_state) for (const auto& state : scene.runtime_ui_input_fields()) if (state.id == object->id()) {
                visual.data.utf8_text = state.display_text;
                placeholder = state.placeholder; focused = state.focused; caret = state.caret_codepoints;
                anchor = state.anchor_codepoints;
                visual.text_revision = state.text_revision;
                visual.scroll_x = state.scroll_x;
                visual.sensitive_text=state.visible_password;
                visual.password_revealed=state.password_revealed;
                if (state.composing) visual.composition_range={{state.composition_begin,state.composition_end}};
                break;
            }
            if (placeholder) visual.data.utf8_text = config.placeholder;
            visual.data.font_size = config.font_size;
            visual.data.color = config.text_color;
            if (placeholder || !config.interactable) visual.data.color.a *= 0.5f;
            visual.data.wrap = false;
            visual.data.vertical_align = UiTextVerticalAlign::Middle;
            visual.padding = config.padding;
            visual.placeholder = placeholder;
            visual.control_order = 2;
            visual.password_control=config.password;
            if (focused) { visual.caret_codepoints = caret; visual.anchor_codepoints = anchor; }
            out.push_back(std::move(visual));
        }
    }
    return out;
}

} // namespace sentwin::runtime::ui
