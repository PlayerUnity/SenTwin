#pragma once

#include "Component.h"
#include "Transform.h"

#include <glm/glm.hpp>
#include <cstdint>
#include <memory>

class GameObjectHierarchy;

class TransformComponent final : public Component {
public:
    TransformComponent();
    explicit TransformComponent(Transform local_transform);

    Transform& local_transform() {
        local_dirty_ = true;
        return local_transform_;
    }
    const Transform& local_transform() const { return local_transform_; }

    glm::vec3& local_position() {
        local_dirty_ = true;
        return local_transform_.position;
    }
    const glm::vec3& local_position() const {
        return local_transform_.position;
    }
    glm::quat& local_rotation() {
        local_dirty_ = true;
        return local_transform_.rotation;
    }
    const glm::quat& local_rotation() const {
        return local_transform_.rotation;
    }
    glm::vec3& local_scale() {
        local_dirty_ = true;
        return local_transform_.scale;
    }
    const glm::vec3& local_scale() const { return local_transform_.scale; }

    const glm::mat4& world_transform() const { return world_transform_; }
    glm::vec3 world_position() const {
        return glm::vec3(world_transform_[3]);
    }
    bool local_dirty() const { return local_dirty_; }
    bool world_dirty() const { return world_dirty_; }
    uint64_t local_generation() const { return local_generation_; }
    uint64_t world_generation() const { return world_generation_; }
    std::unique_ptr<Component> clone() const override;

private:
    friend class GameObjectHierarchy;
    bool refresh_local_transform();
    void set_world_transform(const glm::mat4& world_transform);

    Transform local_transform_;
    glm::mat4 cached_local_transform_{1.0f};
    glm::mat4 world_transform_{1.0f};
    bool local_dirty_ = true;
    bool world_dirty_ = true;
    uint64_t local_generation_ = 1;
    uint64_t world_generation_ = 1;
};
