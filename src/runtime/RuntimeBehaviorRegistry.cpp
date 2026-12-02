#include "RuntimeBehaviorRegistry.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <type_traits>
#include <unordered_set>

namespace sentwin::runtime {
namespace {

template <typename T>
bool finite_vector(const T& value) {
    for (int index = 0; index < value.length(); ++index)
        if (!std::isfinite(value[index])) return false;
    return true;
}

RuntimeBehaviorRegistryResult failed(
    RuntimeBehaviorRegistryStatus status, std::string diagnostic) {
    return {status, std::move(diagnostic)};
}

bool in_range(
    const sentwin::scene::BehaviorPropertyValue& value,
    const std::optional<sentwin::scene::BehaviorPropertyValue>& minimum,
    const std::optional<sentwin::scene::BehaviorPropertyValue>& maximum) {
    return std::visit([&](const auto& item) {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, std::int32_t> ||
                      std::is_same_v<T, float>) {
            const T* low = minimum ? std::get_if<T>(&*minimum) : nullptr;
            const T* high = maximum ? std::get_if<T>(&*maximum) : nullptr;
            return (!low || item >= *low) && (!high || item <= *high) &&
                (!std::is_same_v<T, float> || std::isfinite(item));
        } else if constexpr (std::is_same_v<T, glm::vec2> ||
                             std::is_same_v<T, glm::vec3>) {
            const T* low = minimum ? std::get_if<T>(&*minimum) : nullptr;
            const T* high = maximum ? std::get_if<T>(&*maximum) : nullptr;
            bool finite = true;
            for (glm::length_t index = 0; index < item.length(); ++index)
                finite &= std::isfinite(item[index]);
            return finite && (!low || glm::all(glm::greaterThanEqual(item, *low))) &&
                (!high || glm::all(glm::lessThanEqual(item, *high)));
        }
        return !minimum && !maximum;
    }, value);
}

const RuntimeBehaviorPropertyDescriptor* find_property(
    const RuntimeBehaviorDescriptor& descriptor,
    std::string_view property_id) {
    const auto found = std::ranges::find(
        descriptor.property_descriptors, property_id,
        &RuntimeBehaviorPropertyDescriptor::property_id);
    return found == descriptor.property_descriptors.end() ? nullptr : &*found;
}

} // namespace

BehaviorPropertyValueType behavior_property_value_type(
    const sentwin::scene::BehaviorPropertyValue& value) noexcept {
    return std::visit([](const auto& item) {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, bool>)
            return BehaviorPropertyValueType::Bool;
        else if constexpr (std::is_same_v<T, std::int32_t>)
            return BehaviorPropertyValueType::Int;
        else if constexpr (std::is_same_v<T, float>)
            return BehaviorPropertyValueType::Float;
        else if constexpr (std::is_same_v<T, glm::vec2>)
            return BehaviorPropertyValueType::Vec2;
        else if constexpr (std::is_same_v<T, glm::vec3>)
            return BehaviorPropertyValueType::Vec3;
        else if constexpr (std::is_same_v<T, std::string>)
            return BehaviorPropertyValueType::String;
        else if constexpr (std::is_same_v<T, GameObjectId>)
            return BehaviorPropertyValueType::GameObjectId;
        else
            return BehaviorPropertyValueType::AssetUuid;
    }, value);
}

RuntimeBehaviorRegistryResult RuntimeBehaviorRegistry::register_behavior(
    RuntimeBehaviorDescriptor descriptor) {
    if (!descriptor.stable_behavior_type_id.valid() ||
        descriptor.display_name.empty() || descriptor.category.empty() ||
        !descriptor.factory)
        return failed(RuntimeBehaviorRegistryStatus::InvalidDescriptor,
            "Behavior descriptor requires stable TypeId, display metadata, and factory");

    std::unordered_set<std::string> property_ids;
    for (const RuntimeBehaviorPropertyDescriptor& property :
         descriptor.property_descriptors) {
        if (property.property_id.empty() ||
            !property_ids.insert(property.property_id).second ||
            behavior_property_value_type(property.default_value) !=
                property.value_type ||
            (property.minimum && behavior_property_value_type(*property.minimum) !=
                property.value_type) ||
            (property.maximum && behavior_property_value_type(*property.maximum) !=
                property.value_type) ||
            !in_range(property.default_value, property.minimum, property.maximum))
            return failed(RuntimeBehaviorRegistryStatus::InvalidDescriptor,
                "Behavior descriptor contains an invalid property: " +
                    property.property_id);
    }

    const std::string key = descriptor.stable_behavior_type_id.value;
    if (descriptors_.contains(key))
        return failed(RuntimeBehaviorRegistryStatus::DuplicateTypeId,
            "Behavior TypeId is already registered: " + key);
    descriptors_.emplace(key, std::move(descriptor));
    return {};
}

const RuntimeBehaviorDescriptor* RuntimeBehaviorRegistry::find(
    const sentwin::scene::BehaviorTypeId& type_id) const noexcept {
    const auto found = descriptors_.find(type_id.value);
    return found == descriptors_.end() ? nullptr : &found->second;
}

RuntimeBehaviorRegistryResult RuntimeBehaviorRegistry::validate_component(
    const sentwin::scene::BehaviorComponent& component) const {
    const RuntimeBehaviorDescriptor* descriptor = find(
        component.behavior_type_id());
    if (!descriptor)
        return failed(RuntimeBehaviorRegistryStatus::MissingType,
            "Behavior TypeId is not registered; serialized data was preserved: " +
                component.behavior_type_id().value);

    std::unordered_set<std::string> property_ids;
    for (const sentwin::scene::SerializedBehaviorProperty& property :
         component.serialized_properties()) {
        if (!property_ids.insert(property.property_id).second)
            return failed(RuntimeBehaviorRegistryStatus::InvalidProperties,
                "Behavior contains duplicate PropertyId: " + property.property_id);
        const RuntimeBehaviorPropertyDescriptor* property_descriptor =
            find_property(*descriptor, property.property_id);
        if (!property_descriptor)
            return failed(RuntimeBehaviorRegistryStatus::InvalidProperties,
                "Behavior contains unknown PropertyId: " + property.property_id);
        if (behavior_property_value_type(property.value) !=
                property_descriptor->value_type ||
            !in_range(property.value, property_descriptor->minimum,
                property_descriptor->maximum))
            return failed(RuntimeBehaviorRegistryStatus::InvalidProperties,
                "Behavior property has an invalid type or range: " +
                    property.property_id);
    }
    return {};
}

RuntimeBehaviorFactoryResult RuntimeBehaviorRegistry::create_instance(
    const sentwin::scene::BehaviorTypeId& type_id,
    const sentwin::scene::BehaviorComponent& component) const noexcept {
    const RuntimeBehaviorDescriptor* descriptor = find(type_id);
    if (!descriptor)
        return {{RuntimeBehaviorRegistryStatus::MissingType,
            "Behavior TypeId is not registered: " + type_id.value}, nullptr};
    try {
        std::unique_ptr<IRuntimeBehavior> instance = descriptor->factory(component);
        if (!instance)
            return {{RuntimeBehaviorRegistryStatus::FactoryFailed,
                "Behavior factory returned no instance: " + type_id.value}, nullptr};
        return {{}, std::move(instance)};
    } catch (const std::exception& error) {
        return {{RuntimeBehaviorRegistryStatus::FactoryFailed,
            "Behavior factory failed: " + std::string(error.what())}, nullptr};
    } catch (...) {
        return {{RuntimeBehaviorRegistryStatus::FactoryFailed,
            "Behavior factory failed with an unknown exception"}, nullptr};
    }
}

void sort_runtime_behaviors(
    std::vector<RuntimeBehaviorSortEntry>& entries) {
    std::ranges::stable_sort(entries, [](const auto& left, const auto& right) {
        if (left.execution_order != right.execution_order)
            return left.execution_order < right.execution_order;
        if (left.game_object_id != right.game_object_id)
            return left.game_object_id.value() < right.game_object_id.value();
        return left.component_slot < right.component_slot;
    });
}

} // namespace sentwin::runtime
std::vector<const sentwin::runtime::RuntimeBehaviorDescriptor*>
sentwin::runtime::RuntimeBehaviorRegistry::descriptors() const {
    std::vector<const RuntimeBehaviorDescriptor*> result;
    result.reserve(descriptors_.size());
    for (const auto& [id, descriptor] : descriptors_)
        result.push_back(&descriptor);
    std::ranges::sort(result, [](const auto* left, const auto* right) {
        if (left->category != right->category)
            return left->category < right->category;
        return left->display_name < right->display_name;
    });
    return result;
}
