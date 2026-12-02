#pragma once
#include "RuntimeUIInputFieldSystem.h"
#include "../../scene/Scene.h"
#include "../../scene/UIInputFieldComponent.h"

namespace sentwin::runtime::ui {
inline std::vector<UiInputFieldCandidate> capture_scene_ui_input_fields(const Scene& scene) {
    std::vector<UiInputFieldCandidate> result;
    for (const auto& object : scene.game_objects()) {
        if (!object) continue; // Keep values while inactive; layout gates focus/rendering.
        if (const auto* field = object->component<UIInputFieldComponent>())
            result.push_back({object->id(), field->instance_identity(), field->data()});
    }
    return result;
}
// Input geometry is independent of background opacity. Never submitted to GPU.
inline void append_input_field_hit_commands(std::span<const UiLayoutEntry> layout,
    std::span<const UiInputFieldCandidate> fields, std::vector<UIDrawCommand>& commands) {
    for (const auto& field : fields) {
        if (!field.data.enabled || !field.data.interactable) continue;
        for (const auto& entry : layout) if (entry.game_object_id == field.id) {
            UIDrawCommand hit;
            hit.game_object_id = field.id; hit.canvas_id = entry.canvas_id;
            hit.target_identity = field.component_identity; hit.input_field_surface = true;
            hit.screen_rect = entry.screen_rect; hit.clip_rect = entry.clip_rect;
            hit.canvas_sort_order = entry.canvas_sort_order; hit.paint_order = entry.paint_order;
            hit.transform = entry.transform; hit.clip_polygon = entry.clip_polygon;
            commands.push_back(std::move(hit));
            break;
        }
    }
}
} // namespace sentwin::runtime::ui
