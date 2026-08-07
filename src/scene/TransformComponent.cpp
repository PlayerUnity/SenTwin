#include "TransformComponent.h"

#include <glm/common.hpp>

#include <utility>

namespace {
bool matrix_equal(const glm::mat4& left, const glm::mat4& right) {
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row)
            if (left[column][row] != right[column][row]) return false;
    return true;
}
}

TransformComponent::TransformComponent()
    : Component(ComponentType::Transform),
      cached_local_transform_(local_transform_.matrix()),
      world_transform_(cached_local_transform_) {
}

TransformComponent::TransformComponent(Transform local_transform)
    : Component(ComponentType::Transform),
      local_transform_(std::move(local_transform)),
      cached_local_transform_(local_transform_.matrix()),
      world_transform_(local_transform_.matrix()) {
}

bool TransformComponent::refresh_local_transform() {
    const glm::mat4 current = local_transform_.matrix();
    const bool changed = !matrix_equal(current, cached_local_transform_);
    if (changed) {
        cached_local_transform_ = current;
        ++local_generation_;
        world_dirty_ = true;
    }
    local_dirty_ = false;
    return changed;
}

void TransformComponent::set_world_transform(
    const glm::mat4& world_transform) {
    if (!matrix_equal(world_transform_, world_transform)) {
        world_transform_ = world_transform;
        ++world_generation_;
    }
    world_dirty_ = false;
}

std::unique_ptr<Component> TransformComponent::clone() const {
    return std::make_unique<TransformComponent>(local_transform_);
}
