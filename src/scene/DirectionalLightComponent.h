#pragma once

#include "Component.h"

#include <glm/glm.hpp>
#include <cstdint>
#include <memory>

class DirectionalLightComponent final : public Component {
public:
    static constexpr float kDefaultShadowBias = 0.001f;
    static constexpr float kDefaultShadowNormalBias = 0.02f;
    static constexpr float kDefaultShadowDistance = 100.0f;
    static constexpr std::uint32_t kDefaultShadowResolution = 2048;

    DirectionalLightComponent(
        glm::vec3 color = glm::vec3(1.0f, 0.96f, 0.84f),
        float intensity = 1.0f,
        bool cast_shadows = true,
        float shadow_strength = 1.0f,
        float shadow_bias = kDefaultShadowBias,
        float shadow_normal_bias = kDefaultShadowNormalBias,
        float shadow_distance = kDefaultShadowDistance,
        std::uint32_t shadow_resolution = kDefaultShadowResolution);

    const glm::vec3& color() const { return color_; }
    float intensity() const { return intensity_; }
    void set_color(const glm::vec3& value);
    void set_intensity(float value);
    bool cast_shadows() const noexcept { return cast_shadows_; }
    float shadow_strength() const noexcept { return shadow_strength_; }
    float shadow_bias() const noexcept { return shadow_bias_; }
    float shadow_normal_bias() const noexcept { return shadow_normal_bias_; }
    float shadow_distance() const noexcept { return shadow_distance_; }
    std::uint32_t shadow_resolution() const noexcept { return shadow_resolution_; }
    void set_cast_shadows(bool value) noexcept { cast_shadows_ = value; }
    void set_shadow_strength(float value);
    void set_shadow_bias(float value);
    void set_shadow_normal_bias(float value);
    void set_shadow_distance(float value);
    bool set_shadow_resolution(std::uint32_t value) noexcept;
    static bool valid_shadow_resolution(std::uint32_t value) noexcept;

    std::unique_ptr<Component> clone() const override;

private:
    glm::vec3 color_{1.0f, 0.96f, 0.84f};
    float intensity_ = 1.0f;
    bool cast_shadows_ = true;
    float shadow_strength_ = 1.0f;
    float shadow_bias_ = kDefaultShadowBias;
    float shadow_normal_bias_ = kDefaultShadowNormalBias;
    float shadow_distance_ = kDefaultShadowDistance;
    std::uint32_t shadow_resolution_ = kDefaultShadowResolution;
};
