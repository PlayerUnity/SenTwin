#pragma once

#include "UIRectLayout.h"
#include "../../scene/Scene.h"
#include "../../scene/UICanvasComponent.h"
#include "../../scene/UIRectComponent.h"

#include <algorithm>
#include <bit>
#include <vector>

namespace sentwin::runtime::ui {

// Scene adapter uses only stable IDs while traversing. No parallel UI tree,
// cached Component pointer, ImGui, Vulkan command or platform API is created.
inline UiRectLayoutResult resolve_scene_rect(
    const Scene& scene, const GameObjectId& id, UiVec2 viewport) {
    const GameObject* target = scene.game_object(id);
    if (!target || !target->component<UIRectComponent>())
        return {UiRectLayoutStatus::MissingRect};
    if (!scene.game_object_active_in_hierarchy(id))
        return {UiRectLayoutStatus::Inactive};
    std::vector<GameObjectId> lineage;
    GameObjectId current = id;
    const UICanvasComponent* canvas = nullptr;
    while (current.valid()) {
        const GameObject* object = scene.game_object(current);
        if (!object) return {UiRectLayoutStatus::InvalidData};
        lineage.push_back(current);
        canvas = object->component<UICanvasComponent>();
        if (canvas) break;
        current = object->parent_id();
        if (lineage.size() > scene.game_objects().size())
            return {UiRectLayoutStatus::InvalidData};
    }
    if (!canvas) return {UiRectLayoutStatus::NoCanvas};
    auto result = canvas_layout(canvas->data(), viewport);
    if (!result.valid()) return result;
    std::uint64_t fingerprint = 14695981039346656037ull;
    const auto mix = [&](std::uint32_t bits) {
        fingerprint ^= bits;
        fingerprint *= 1099511628211ull;
    };
    const auto mix_vec = [&](UiVec2 value) {
        mix(std::bit_cast<std::uint32_t>(value.x));
        mix(std::bit_cast<std::uint32_t>(value.y));
    };
    mix_vec(viewport);
    mix_vec(canvas->data().reference_resolution);
    mix(static_cast<std::uint32_t>(canvas->data().render_mode));
    mix_vec(canvas->data().world_size);mix_vec(canvas->data().world_pivot);
    mix(std::bit_cast<std::uint32_t>(canvas->data().world_units_per_ui_unit));
    mix(static_cast<std::uint32_t>(canvas->data().scale_mode));
    mix(std::bit_cast<std::uint32_t>(canvas->data().match_width_or_height));
    std::reverse(lineage.begin(), lineage.end());
    for (const auto& node_id : lineage) {
        const GameObject* object = scene.game_object(node_id);
        if (!object) return {UiRectLayoutStatus::InvalidData};
        if (const auto* rect = object->component<UIRectComponent>()) {
            const auto& data = rect->data();
            mix_vec(data.anchor_min); mix_vec(data.anchor_max);
            mix_vec(data.pivot); mix_vec(data.anchored_position);
            mix_vec(data.size_delta); mix_vec(data.minimum_size);
            mix(std::bit_cast<std::uint32_t>(data.rotation_degrees));
            mix(data.enabled ? 1u : 0u);
            result = calculate_rect_layout(rect->data(), result.logical_rect,
                result.canvas_scale);
            if (!result.valid()) return result;
            result.rect_generation = rect->layout_generation();
        }
    }
    result.dependency_fingerprint = fingerprint;
    return result;
}

} // namespace sentwin::runtime::ui
