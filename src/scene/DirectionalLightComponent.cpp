#include "DirectionalLightComponent.h"

#include <algorithm>

DirectionalLightComponent::DirectionalLightComponent(
    glm::vec3 color,
    float intensity,
    bool cast_shadows,
    float shadow_strength,
    float shadow_bias,
    float shadow_normal_bias,
    float shadow_distance,
    std::uint32_t shadow_resolution)
    : Component(ComponentType::DirectionalLight) {
    set_color(color);
    set_intensity(intensity);
    set_cast_shadows(cast_shadows);
    set_shadow_strength(shadow_strength);
    set_shadow_bias(shadow_bias);
    set_shadow_normal_bias(shadow_normal_bias);
    set_shadow_distance(shadow_distance);
    set_shadow_resolution(shadow_resolution);
}

void DirectionalLightComponent::set_shadow_strength(float value) {
    shadow_strength_ = std::clamp(value, 0.0f, 1.0f);
}

void DirectionalLightComponent::set_shadow_bias(float value) {
    shadow_bias_ = std::clamp(value, 0.0f, 0.1f);
}

void DirectionalLightComponent::set_shadow_normal_bias(float value) {
    shadow_normal_bias_ = std::clamp(value, 0.0f, 1.0f);
}

void DirectionalLightComponent::set_shadow_distance(float value) {
    shadow_distance_ = std::clamp(value, 0.1f, 100000.0f);
}

bool DirectionalLightComponent::valid_shadow_resolution(
    std::uint32_t value) noexcept {
    return value == 1024 || value == 2048 || value == 4096;
}

bool DirectionalLightComponent::set_shadow_resolution(
    std::uint32_t value) noexcept {
    if (!valid_shadow_resolution(value)) return false;
    shadow_resolution_ = value;
    return true;
}

void DirectionalLightComponent::set_color(const glm::vec3& value) {
    color_ = glm::max(value, glm::vec3(0.0f));
}

void DirectionalLightComponent::set_intensity(float value) {
    intensity_ = std::max(value, 0.0f);
}

std::unique_ptr<Component> DirectionalLightComponent::clone() const {
    return std::make_unique<DirectionalLightComponent>(
        color_, intensity_, cast_shadows_, shadow_strength_, shadow_bias_,
        shadow_normal_bias_, shadow_distance_, shadow_resolution_);
}
