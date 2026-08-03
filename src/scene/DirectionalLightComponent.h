#pragma once

#include "Component.h"

#include <glm/glm.hpp>
#include <memory>

class DirectionalLightComponent final : public Component {
public:
    DirectionalLightComponent(
        glm::vec3 color = glm::vec3(1.0f, 0.96f, 0.84f),
        float intensity = 1.0f);

    const glm::vec3& color() const { return color_; }
    float intensity() const { return intensity_; }
    void set_color(const glm::vec3& value);
    void set_intensity(float value);

    std::unique_ptr<Component> clone() const override;

private:
    glm::vec3 color_{1.0f, 0.96f, 0.84f};
    float intensity_ = 1.0f;
};
