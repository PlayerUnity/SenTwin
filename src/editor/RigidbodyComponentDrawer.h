#pragma once
#include "InspectorPropertyEdit.h"
#include <array>

namespace sentwin::editor {
struct RigidbodyDrawerData {
    bool enabled = true, use_gravity = true, freeze_rotation = false, allow_sleep = true;
    bool is_sleeping = false, has_collider = false;
    float mass = 1.f, linear_damping = .05f, angular_damping = .05f;
    float max_linear_velocity = 500.f, max_angular_velocity = 47.12389f;
    glm::vec3 initial_linear_velocity{0.f}, initial_angular_velocity{0.f};
    sentwin::scene::ComponentPropertyEnumValue motion{sentwin::scene::ComponentPropertyEnumType::RigidbodyMotion,0};
    sentwin::scene::ComponentPropertyEnumValue interpolation{sentwin::scene::ComponentPropertyEnumType::RigidbodyInterpolation,0};
    sentwin::scene::ComponentPropertyEnumValue collision{sentwin::scene::ComponentPropertyEnumType::RigidbodyCollisionDetection,0};
};
std::array<InspectorPropertyEdit,14> draw_rigidbody_component_fields(
    const InspectorPropertyTarget&,RigidbodyDrawerData);
}
