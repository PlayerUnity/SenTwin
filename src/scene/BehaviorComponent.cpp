#include "BehaviorComponent.h"

#include <type_traits>

namespace sentwin::scene {

BehaviorComponent::BehaviorComponent()
    : Component(ComponentType::Behavior) {}

BehaviorComponent::BehaviorComponent(
    BehaviorTypeId type_id,
    bool enabled,
    std::vector<SerializedBehaviorProperty> properties,
    std::int32_t execution_order)
    : Component(ComponentType::Behavior),
      type_id_(std::move(type_id)),
      enabled_(enabled),
      properties_(std::move(properties)),
      execution_order_(execution_order) {
    reset_runtime_state();
}

void BehaviorComponent::set_behavior_type_id(BehaviorTypeId value) {
    type_id_ = std::move(value);
    reset_runtime_state();
}

void BehaviorComponent::resolve_runtime_type(bool available) noexcept {
    ++runtime_instance_generation_;
    runtime_state_ = available
        ? BehaviorRuntimeState::Ready
        : BehaviorRuntimeState::MissingType;
}

void BehaviorComponent::reset_runtime_state() noexcept {
    runtime_instance_generation_ = 0;
    runtime_state_ = BehaviorRuntimeState::MissingType;
}

std::unique_ptr<Component> BehaviorComponent::clone() const {
    // Runtime state belongs to one Play Session and is intentionally reset.
    return std::make_unique<BehaviorComponent>(
        type_id_, enabled_, properties_, execution_order_);
}

bool behavior_property_value_equal(
    const BehaviorPropertyValue& left,
    const BehaviorPropertyValue& right) noexcept {
    if (left.index() != right.index()) return false;
    return std::visit([&](const auto& value) {
        using T = std::decay_t<decltype(value)>;
        const T* other = std::get_if<T>(&right);
        if (!other) return false;
        if constexpr (std::is_same_v<T, glm::vec2> ||
                      std::is_same_v<T, glm::vec3> ||
                      std::is_same_v<T, glm::vec4>)
            return glm::all(glm::equal(value, *other));
        else
            return value == *other;
    }, left);
}

} // namespace sentwin::scene
