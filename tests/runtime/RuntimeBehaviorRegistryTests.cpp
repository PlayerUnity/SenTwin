#include "runtime/RuntimeBehaviorRegistry.h"

#include <iostream>
#include <stdexcept>

namespace {

bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

class BuiltinBehavior final : public sentwin::runtime::IRuntimeBehavior {};

sentwin::runtime::RuntimeBehaviorDescriptor spinner_descriptor() {
    using namespace sentwin::runtime;
    using namespace sentwin::scene;
    RuntimeBehaviorDescriptor descriptor;
    descriptor.stable_behavior_type_id = {"sentwin.builtin.spinner"};
    descriptor.display_name = "Spinner";
    descriptor.category = "Built-in";
    descriptor.factory = [](const sentwin::scene::BehaviorComponent&) {
        return std::make_unique<BuiltinBehavior>();
    };
    descriptor.execution_order = -10;
    descriptor.allow_multiple = false;
    descriptor.play_mode_only = true;
    descriptor.property_descriptors = {
        {"enabled_axis", BehaviorPropertyValueType::Bool, true},
        {"speed", BehaviorPropertyValueType::Float, 1.0f,
            BehaviorPropertyValue{0.0f}, BehaviorPropertyValue{20.0f}},
        {"axis", BehaviorPropertyValueType::Vec3,
            glm::vec3(0.0f, 1.0f, 0.0f)},
        {"target", BehaviorPropertyValueType::GameObjectId, GameObjectId{}},
        {"material", BehaviorPropertyValueType::AssetUuid,
            BehaviorAssetUuid{}},
    };
    return descriptor;
}

} // namespace

int main() {
    using namespace sentwin::runtime;
    using namespace sentwin::scene;
    bool passed = true;

    RuntimeBehaviorRegistry registry;
    passed &= require(registry.register_behavior(spinner_descriptor()).success() &&
            registry.size() == 1,
        "Built-in C++ Behavior registration failed");
    passed &= require(registry.register_behavior(spinner_descriptor()).status ==
            RuntimeBehaviorRegistryStatus::DuplicateTypeId,
        "Duplicate Behavior TypeId was accepted");
    const RuntimeBehaviorDescriptor* descriptor = registry.find(
        BehaviorTypeId{"sentwin.builtin.spinner"});
    passed &= require(descriptor && descriptor->display_name == "Spinner" &&
            descriptor->execution_order == -10 && !descriptor->allow_multiple &&
            descriptor->play_mode_only,
        "Registered Behavior descriptor metadata changed");

    BehaviorComponent valid(
        {"sentwin.builtin.spinner"}, true,
        {{"speed", 5.0f}, {"axis", glm::vec3(1.0f, 0.0f, 0.0f)},
         {"material", BehaviorAssetUuid{"material-uuid"}}});
    passed &= require(registry.validate_component(valid).success(),
        "Valid Behavior properties were rejected");
    valid.serialized_properties()[0].value = 50.0f;
    passed &= require(registry.validate_component(valid).status ==
            RuntimeBehaviorRegistryStatus::InvalidProperties,
        "Out-of-range Behavior property was accepted");
    valid.serialized_properties()[0].value = std::int32_t{5};
    passed &= require(registry.validate_component(valid).status ==
            RuntimeBehaviorRegistryStatus::InvalidProperties,
        "Wrong Behavior property type was accepted");
    valid.serialized_properties()[0].value = 5.0f;

    BehaviorComponent missing(
        {"missing.behavior"}, true,
        {{"unknown_saved_value", std::string("preserve me")}});
    const auto saved_properties = missing.serialized_properties();
    passed &= require(registry.validate_component(missing).status ==
            RuntimeBehaviorRegistryStatus::MissingType &&
            missing.behavior_type_id().value == "missing.behavior" &&
            missing.serialized_properties().size() == saved_properties.size() &&
            behavior_property_value_equal(
                missing.serialized_properties()[0].value,
                saved_properties[0].value),
        "Missing Behavior validation destroyed saved data");

    auto instance = registry.create_instance(
        {"sentwin.builtin.spinner"}, valid);
    passed &= require(instance.success() && instance.instance != nullptr,
        "Behavior factory did not create a Play Session instance");
    passed &= require(registry.create_instance(
            {"missing.behavior"}, valid).status ==
            RuntimeBehaviorRegistryStatus::MissingType,
        "Missing Behavior factory lookup did not fail safely");

    RuntimeBehaviorDescriptor null_factory = spinner_descriptor();
    null_factory.stable_behavior_type_id = {"sentwin.builtin.null"};
    null_factory.factory = [](const sentwin::scene::BehaviorComponent&) {
        return std::unique_ptr<IRuntimeBehavior>{};
    };
    registry.register_behavior(std::move(null_factory));
    passed &= require(registry.create_instance(
            {"sentwin.builtin.null"}, valid).status ==
            RuntimeBehaviorRegistryStatus::FactoryFailed,
        "Null Behavior factory result was accepted");
    RuntimeBehaviorDescriptor throwing_factory = spinner_descriptor();
    throwing_factory.stable_behavior_type_id = {"sentwin.builtin.throwing"};
    throwing_factory.factory = [](const sentwin::scene::BehaviorComponent&)
        -> std::unique_ptr<IRuntimeBehavior> {
        throw std::runtime_error("factory error");
    };
    registry.register_behavior(std::move(throwing_factory));
    passed &= require(
        registry.create_instance(
            {"sentwin.builtin.throwing"}, valid).status ==
            RuntimeBehaviorRegistryStatus::FactoryFailed,
        "Throwing Behavior factory escaped the Registry");

    std::vector<RuntimeBehaviorSortEntry> order{
        {GameObjectId::from_string("object-b"), 0, -10},
        {GameObjectId::from_string("object-a"), 2, -10},
        {GameObjectId::from_string("object-a"), 1, -10},
        {GameObjectId::from_string("object-z"), 0, -20},
    };
    sort_runtime_behaviors(order);
    passed &= require(order[0].execution_order == -20 &&
            order[1].game_object_id.value() == "object-a" &&
            order[1].component_slot == 1 && order[2].component_slot == 2 &&
            order[3].game_object_id.value() == "object-b",
        "Behavior execution order is not stable");

    return passed ? 0 : 1;
}
