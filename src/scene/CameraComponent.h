#pragma once

#include "Component.h"

#include <memory>

class CameraComponent final : public Component {
public:
    CameraComponent(
        float field_of_view_degrees = 45.0f,
        float near_plane = 0.1f,
        float far_plane = 10000.0f);

    float field_of_view_degrees() const { return field_of_view_degrees_; }
    float near_plane() const { return near_plane_; }
    float far_plane() const { return far_plane_; }

    void set_field_of_view_degrees(float value) noexcept;
    void set_near_plane(float value);
    void set_far_plane(float value);

    std::unique_ptr<Component> clone() const override;

private:
    float field_of_view_degrees_ = 45.0f;
    float near_plane_ = 0.1f;
    float far_plane_ = 10000.0f;
};
