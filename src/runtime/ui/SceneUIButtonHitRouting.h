#pragma once

#include "UIDrawCommand.h"
#include "../../scene/Scene.h"
#include "../../scene/UIButtonComponent.h"
#include "../../scene/UIInputFieldComponent.h"

namespace sentwin::runtime::ui {

// Resolve an Image (including a child graphic) to its nearest Button owner.
// This changes only the event target, never the visual's layout or paint order.
inline void route_button_hit_targets(const Scene& scene,
    std::span<UIDrawCommand> commands) {
    for (auto& command : commands) {
        GameObjectId ancestor = command.game_object_id;
        for (std::size_t depth = 0; ancestor.valid() &&
             depth < scene.game_objects().size(); ++depth) {
            const auto* object = scene.game_object(ancestor);
            if (!object) break;
            if (const auto* field = object->component<UIInputFieldComponent>()) {
                command.raycast_target = command.raycast_target && field->data().enabled &&
                    field->data().interactable && scene.game_object_active_in_hierarchy(ancestor);
                command.game_object_id = ancestor;
                command.target_identity = field->instance_identity();
                break;
            }
            if (const auto* button = object->component<UIButtonComponent>()) {
                command.raycast_target = command.raycast_target &&
                    button->data().enabled && button->data().interactable &&
                    scene.game_object_active_in_hierarchy(ancestor);
                command.game_object_id = ancestor;
                command.target_identity = button->instance_identity();
                break;
            }
            ancestor = object->parent_id();
        }
    }
}

} // namespace sentwin::runtime::ui
