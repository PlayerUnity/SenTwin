#include "TransformComponent.h"

#include <utility>

TransformComponent::TransformComponent()
    : Component(ComponentType::Transform) {
}

TransformComponent::TransformComponent(Transform local_transform)
    : Component(ComponentType::Transform),
      local_transform_(std::move(local_transform)),
      world_transform_(local_transform_.matrix()) {
}

std::unique_ptr<Component> TransformComponent::clone() const {
    return std::make_unique<TransformComponent>(local_transform_);
}
