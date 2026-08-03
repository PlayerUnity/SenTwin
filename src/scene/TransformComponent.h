#pragma once

#include "Component.h"
#include "Transform.h"

#include <glm/glm.hpp>
#include <memory>

class GameObjectHierarchy;

class TransformComponent final : public Component {
public:
    TransformComponent();
    explicit TransformComponent(Transform local_transform);

    Transform& local_transform() { return local_transform_; }
    const Transform& local_transform() const { return local_transform_; }

    glm::vec3& local_position() { return local_transform_.position; }
    const glm::vec3& local_position() const {
        return local_transform_.position;
    }
    glm::quat& local_rotation() { return local_transform_.rotation; }
    const glm::quat& local_rotation() const {
        return local_transform_.rotation;
    }
    glm::vec3& local_scale() { return local_transform_.scale; }
    const glm::vec3& local_scale() const { return local_transform_.scale; }

    const glm::mat4& world_transform() const { return world_transform_; }
    glm::vec3 world_position() const {
        return glm::vec3(world_transform_[3]);
    }
    std::unique_ptr<Component> clone() const override;

private:
    friend class GameObjectHierarchy;
    void set_world_transform(const glm::mat4& world_transform) {
        world_transform_ = world_transform;
    }

    Transform local_transform_;
    glm::mat4 world_transform_{1.0f};
};
