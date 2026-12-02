#pragma once

#include <cstdint>
#include <memory>

enum class ComponentType : uint16_t {
    Unknown = 0,
    Transform,
    MeshRenderer,
    Model,
    Camera,
    DirectionalLight,
    Script,
    Custom,
    Behavior,
    BoxCollider,
    SphereCollider,
    Rigidbody,
    UICanvas,
    UIRect,
    UIImage,
    UIText,
    UIButton,
    UIInputField,
    PointLight,
    SpotLight
};

class Component {
public:
    explicit Component(ComponentType type) : type_(type) {}
    virtual ~Component() = default;

    Component(const Component&) = delete;
    Component& operator=(const Component&) = delete;
    Component(Component&&) = default;
    Component& operator=(Component&&) = default;

    ComponentType type() const { return type_; }
    virtual std::unique_ptr<Component> clone() const { return nullptr; }

private:
    ComponentType type_ = ComponentType::Unknown;
};
