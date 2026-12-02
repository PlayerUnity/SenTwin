#include "ValidationBehaviors.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace sentwin::runtime {
namespace {

template <typename T>
T property_or(const sentwin::scene::BehaviorComponent& component,
    std::string_view id, T fallback) {
    for (const auto& property : component.serialized_properties()) {
        if (property.property_id == id) {
            if (const auto* value = std::get_if<T>(&property.value))
                return *value;
        }
    }
    return fallback;
}

class MoverBehavior final : public IRuntimeBehavior {
public:
    explicit MoverBehavior(const sentwin::scene::BehaviorComponent& component)
        : speed_(property_or(component, kMoverMoveSpeedProperty, 1.0f)),
          direction_(property_or(component, kMoverDirectionProperty,
              glm::vec3(0.0f, 0.0f, 1.0f))),
          local_space_(property_or(component, kMoverLocalSpaceProperty, true)),
          use_input_axis_(property_or(
              component, kMoverUseInputAxisProperty, false)) {}

    RuntimeBehaviorResult on_update(RuntimeBehaviorContext& context) override {
        auto transform = context.local_transform();
        if (!transform || !std::isfinite(context.delta_time) ||
            context.delta_time < 0.0f)
            return RuntimeBehaviorResult::failed(
                "MoverBehavior target or Runtime context is invalid",
                RuntimeBehaviorStatus::InvalidContext);
        glm::vec3 direction = direction_;
        if (use_input_axis_) {
            direction = context.input && context.input->game_view_focused
                ? glm::vec3(context.input->move_axis.x, 0.0f,
                      context.input->move_axis.y)
                : glm::vec3(0.0f);
        }
        const float length = glm::length(direction);
        if (length <= 0.00001f || speed_ == 0.0f || context.delta_time == 0.0f)
            return RuntimeBehaviorResult::no_change();
        direction /= length;
        if (local_space_) direction = transform->rotation * direction;
        transform->position += direction * speed_ * context.delta_time;
        return context.set_runtime_transform(
            context.game_object_id, std::move(*transform));
    }

private:
    float speed_ = 1.0f;
    glm::vec3 direction_{0.0f, 0.0f, 1.0f};
    bool local_space_ = true;
    bool use_input_axis_ = false;
};

class SpawnerBehavior final : public IRuntimeBehavior {
public:
    explicit SpawnerBehavior(const sentwin::scene::BehaviorComponent& component)
        : spawn_on_start_(property_or(
              component, kSpawnerSpawnOnStartProperty, true)),
          interval_(std::max(0.001f, property_or(
              component, kSpawnerSpawnIntervalProperty, 1.0f))),
          maximum_(std::max(0, property_or(
              component, kSpawnerMaxCountProperty, std::int32_t{10}))) {}

    RuntimeBehaviorResult on_start(RuntimeBehaviorContext& context) override {
        return spawn_on_start_ ? spawn(context)
                               : RuntimeBehaviorResult::no_change();
    }

    RuntimeBehaviorResult on_update(RuntimeBehaviorContext& context) override {
        if (!std::isfinite(context.delta_time) || context.delta_time < 0.0f)
            return RuntimeBehaviorResult::failed(
                "SpawnerBehavior received invalid DeltaTime",
                RuntimeBehaviorStatus::InvalidContext);
        elapsed_ += context.delta_time;
        RuntimeBehaviorResult result = RuntimeBehaviorResult::no_change();
        while (count_ < maximum_ && elapsed_ >= interval_) {
            elapsed_ -= interval_;
            result = spawn(context);
            if (!result.success()) return result;
        }
        return result;
    }

private:
    RuntimeBehaviorResult spawn(RuntimeBehaviorContext& context) {
        if (count_ >= maximum_) return RuntimeBehaviorResult::no_change();
        RuntimeGameObjectCreateRequest request;
        request.name = "Runtime Spawn " + std::to_string(count_ + 1);
        const auto created = context.create_runtime_game_object(std::move(request));
        if (created.result.success()) ++count_;
        return created.result;
    }

    bool spawn_on_start_ = true;
    float interval_ = 1.0f;
    std::int32_t maximum_ = 10;
    std::int32_t count_ = 0;
    float elapsed_ = 0.0f;
};

} // namespace

RuntimeBehaviorRegistryResult register_builtin_validation_behaviors(
    RuntimeBehaviorRegistry& registry) {
    RuntimeBehaviorDescriptor mover;
    mover.stable_behavior_type_id = {kMoverBehaviorTypeId};
    mover.display_name = "Mover (Built-in Validation)";
    mover.category = "Built-in Validation";
    mover.factory = [](const sentwin::scene::BehaviorComponent& component) {
        return std::make_unique<MoverBehavior>(component);
    };
    mover.property_descriptors = {
        {kMoverMoveSpeedProperty, BehaviorPropertyValueType::Float, 1.0f},
        {kMoverDirectionProperty, BehaviorPropertyValueType::Vec3,
            glm::vec3(0.0f, 0.0f, 1.0f)},
        {kMoverLocalSpaceProperty, BehaviorPropertyValueType::Bool, true},
        {kMoverUseInputAxisProperty, BehaviorPropertyValueType::Bool, false},
    };
    auto result = registry.register_behavior(std::move(mover));
    if (!result.success()) return result;

    RuntimeBehaviorDescriptor spawner;
    spawner.stable_behavior_type_id = {kSpawnerBehaviorTypeId};
    spawner.display_name = "Spawner (Built-in Validation)";
    spawner.category = "Built-in Validation";
    spawner.factory = [](const sentwin::scene::BehaviorComponent& component) {
        return std::make_unique<SpawnerBehavior>(component);
    };
    spawner.property_descriptors = {
        {kSpawnerSpawnOnStartProperty, BehaviorPropertyValueType::Bool, true},
        {kSpawnerSpawnIntervalProperty, BehaviorPropertyValueType::Float, 1.0f,
            sentwin::scene::BehaviorPropertyValue{0.001f}},
        {kSpawnerMaxCountProperty, BehaviorPropertyValueType::Int,
            std::int32_t{10}, sentwin::scene::BehaviorPropertyValue{std::int32_t{0}}},
    };
    return registry.register_behavior(std::move(spawner));
}

} // namespace sentwin::runtime
