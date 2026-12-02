#include "RotatorBehavior.h"
#include "ValidationBehaviors.h"

#include <glm/gtc/quaternion.hpp>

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

class RotatorBehavior final : public IRuntimeBehavior {
public:
    explicit RotatorBehavior(const sentwin::scene::BehaviorComponent& component)
        : angular_velocity_degrees_(property_or(
              component, kRotatorAngularVelocityProperty, glm::vec3(0.0f, 45.0f, 0.0f))),
          use_local_space_(property_or(
              component, kRotatorUseLocalSpaceProperty, true)) {}

    RuntimeBehaviorResult on_update(RuntimeBehaviorContext& context) override {
        if (!context.valid() || !std::isfinite(context.delta_time) ||
            context.delta_time < 0.0f)
            return RuntimeBehaviorResult::failed(
                "RotatorBehavior received an invalid Runtime context",
                RuntimeBehaviorStatus::InvalidContext);
        auto transform = context.local_transform();
        if (!transform)
            return RuntimeBehaviorResult::failed(
                "RotatorBehavior target or Transform no longer exists",
                RuntimeBehaviorStatus::InvalidContext);
        const glm::quat delta = glm::quat(glm::radians(
            angular_velocity_degrees_ * context.delta_time));
        transform->rotation = glm::normalize(use_local_space_
            ? transform->rotation * delta
            : delta * transform->rotation);
        RuntimeMutationRequest mutation;
        mutation.kind = RuntimeMutationRequest::Kind::SetValue;
        mutation.target_id = context.game_object_id;
        mutation.component_type = ComponentType::Transform;
        mutation.value = *transform;
        return context.submit_runtime_mutation(std::move(mutation));
    }

private:
    glm::vec3 angular_velocity_degrees_{0.0f, 45.0f, 0.0f};
    bool use_local_space_ = true;
};

} // namespace

RuntimeBehaviorRegistryResult register_builtin_runtime_behaviors(
    RuntimeBehaviorRegistry& registry) {
    RuntimeBehaviorDescriptor rotator;
    rotator.stable_behavior_type_id = {kRotatorBehaviorTypeId};
    rotator.display_name = "Rotator";
    rotator.category = "Built-in";
    rotator.factory = [](const sentwin::scene::BehaviorComponent& component) {
        return std::make_unique<RotatorBehavior>(component);
    };
    rotator.property_descriptors = {
        {kRotatorAngularVelocityProperty, BehaviorPropertyValueType::Vec3,
            glm::vec3(0.0f, 45.0f, 0.0f)},
        {kRotatorUseLocalSpaceProperty, BehaviorPropertyValueType::Bool, true},
    };
    auto result = registry.register_behavior(std::move(rotator));
    if (!result.success()) return result;
    return register_builtin_validation_behaviors(registry);
}

} // namespace sentwin::runtime
