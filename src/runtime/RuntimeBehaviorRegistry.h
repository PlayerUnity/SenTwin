#pragma once

#include "RuntimeBehavior.h"
#include "../scene/BehaviorComponent.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace sentwin::runtime {

enum class BehaviorPropertyValueType : std::uint8_t {
    Bool,
    Int,
    Float,
    Vec2,
    Vec3,
    String,
    GameObjectId,
    AssetUuid,
};

BehaviorPropertyValueType behavior_property_value_type(
    const sentwin::scene::BehaviorPropertyValue& value) noexcept;

struct RuntimeBehaviorPropertyDescriptor {
    std::string property_id;
    BehaviorPropertyValueType value_type = BehaviorPropertyValueType::Bool;
    sentwin::scene::BehaviorPropertyValue default_value = false;
    std::optional<sentwin::scene::BehaviorPropertyValue> minimum;
    std::optional<sentwin::scene::BehaviorPropertyValue> maximum;
};

using RuntimeBehaviorFactory =
    std::function<std::unique_ptr<IRuntimeBehavior>(
        const sentwin::scene::BehaviorComponent&)>;

struct RuntimeBehaviorDescriptor {
    sentwin::scene::BehaviorTypeId stable_behavior_type_id;
    std::string display_name;
    std::string category;
    RuntimeBehaviorFactory factory;
    std::vector<RuntimeBehaviorPropertyDescriptor> property_descriptors;
    std::int32_t execution_order = 0;
    bool allow_multiple = false;
    bool play_mode_only = true;
};

enum class RuntimeBehaviorRegistryStatus : std::uint8_t {
    Success,
    DuplicateTypeId,
    InvalidDescriptor,
    MissingType,
    InvalidProperties,
    FactoryFailed,
};

struct RuntimeBehaviorRegistryResult {
    RuntimeBehaviorRegistryStatus status = RuntimeBehaviorRegistryStatus::Success;
    std::string diagnostic;

    bool success() const noexcept {
        return status == RuntimeBehaviorRegistryStatus::Success;
    }
};

struct RuntimeBehaviorFactoryResult : RuntimeBehaviorRegistryResult {
    std::unique_ptr<IRuntimeBehavior> instance;
};

struct RuntimeBehaviorSortEntry {
    GameObjectId game_object_id;
    std::size_t component_slot = 0;
    std::int32_t execution_order = 0;
};

class RuntimeBehaviorRegistry {
public:
    RuntimeBehaviorRegistryResult register_behavior(
        RuntimeBehaviorDescriptor descriptor);
    const RuntimeBehaviorDescriptor* find(
        const sentwin::scene::BehaviorTypeId& type_id) const noexcept;
    RuntimeBehaviorRegistryResult validate_component(
        const sentwin::scene::BehaviorComponent& component) const;
    RuntimeBehaviorFactoryResult create_instance(
        const sentwin::scene::BehaviorTypeId& type_id,
        const sentwin::scene::BehaviorComponent& component) const noexcept;
    std::size_t size() const noexcept { return descriptors_.size(); }
    std::vector<const RuntimeBehaviorDescriptor*> descriptors() const;

private:
    std::unordered_map<std::string, RuntimeBehaviorDescriptor> descriptors_;
};

void sort_runtime_behaviors(
    std::vector<RuntimeBehaviorSortEntry>& entries);

} // namespace sentwin::runtime
