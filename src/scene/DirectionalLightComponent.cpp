#include "DirectionalLightComponent.h"

#include <algorithm>

DirectionalLightComponent::DirectionalLightComponent(
    glm::vec3 color,
    float intensity)
    : Component(ComponentType::DirectionalLight) {
    set_color(color);
    set_intensity(intensity);
}

void DirectionalLightComponent::set_color(const glm::vec3& value) {
    color_ = glm::max(value, glm::vec3(0.0f));
}

void DirectionalLightComponent::set_intensity(float value) {
    intensity_ = std::max(value, 0.0f);
}

std::unique_ptr<Component> DirectionalLightComponent::clone() const {
    return std::make_unique<DirectionalLightComponent>(color_, intensity_);
}
