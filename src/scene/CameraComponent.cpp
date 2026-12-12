#include "CameraComponent.h"

#include <algorithm>

CameraComponent::CameraComponent(
    float field_of_view_degrees,
    float near_plane,
    float far_plane)
    : Component(ComponentType::Camera) {
    set_field_of_view_degrees(field_of_view_degrees);
    set_near_plane(near_plane);
    set_far_plane(far_plane);
}

void CameraComponent::set_field_of_view_degrees(float value) noexcept {
    field_of_view_degrees_ = std::clamp(value, 1.0f, 179.0f);
}

void CameraComponent::set_near_plane(float value) {
    near_plane_ = std::max(value, 0.001f);
    far_plane_ = std::max(far_plane_, near_plane_ + 0.001f);
}

void CameraComponent::set_far_plane(float value) {
    far_plane_ = std::max(value, near_plane_ + 0.001f);
}

std::unique_ptr<Component> CameraComponent::clone() const {
    return std::make_unique<CameraComponent>(
        field_of_view_degrees_, near_plane_, far_plane_);
}
