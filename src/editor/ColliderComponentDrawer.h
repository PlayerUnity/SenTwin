#pragma once
#include "InspectorPropertyEdit.h"
#include <array>

namespace sentwin::editor {
// Authoring value snapshot only; no physics/backend or Component headers.
struct ColliderDrawerData {
    bool enabled = true, is_trigger = false, contact_enabled = true;
    glm::vec3 center{0.f}, size{1.f};
    float friction = .2f, restitution = 0.f, radius = .5f;
    float minimum_extent = .001f; // populated from the existing component constant
};
std::array<InspectorPropertyEdit,7> draw_collider_component_fields(
    const InspectorPropertyTarget&,ColliderDrawerData);
}
