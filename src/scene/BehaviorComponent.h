#pragma once

#include "Component.h"
#include "GameObjectId.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace sentwin::scene {

struct BehaviorTypeId {
    std::string value;
    bool valid() const noexcept { return !value.empty(); }
    friend bool operator==(const BehaviorTypeId&, const BehaviorTypeId&) = default;
};

struct BehaviorAssetUuid {
    std::string value;
    friend bool operator==(const BehaviorAssetUuid&, const BehaviorAssetUuid&) = default;
};

using BehaviorPropertyValue = std::variant<
    bool, std::int32_t, float, glm::vec2, glm::vec3, glm::vec4, std::string,
    GameObjectId, BehaviorAssetUuid>;

struct SerializedBehaviorProperty {
    std::string property_id;
    BehaviorPropertyValue value = false;
};

enum class BehaviorRuntimeState : std::uint8_t {
    Uninitialized,
    MissingType,
    Ready,
    Running,
    Disabled,
    Failed,
    Destroyed,
};

class BehaviorComponent final : public Component {
public:
    BehaviorComponent();
    explicit BehaviorComponent(
        BehaviorTypeId type_id,
        bool enabled = true,
        std::vector<SerializedBehaviorProperty> properties = {},
        std::int32_t execution_order = 0);

    const BehaviorTypeId& behavior_type_id() const noexcept { return type_id_; }
    void set_behavior_type_id(BehaviorTypeId value);
    bool enabled() const noexcept { return enabled_; }
    void set_enabled(bool value) noexcept { enabled_ = value; }
    const std::vector<SerializedBehaviorProperty>& serialized_properties() const noexcept {
        return properties_;
    }
    std::vector<SerializedBehaviorProperty>& serialized_properties() noexcept {
        return properties_;
    }
    std::int32_t execution_order() const noexcept { return execution_order_; }
    void set_execution_order(std::int32_t value) noexcept { execution_order_ = value; }

    std::uint64_t runtime_instance_generation() const noexcept {
        return runtime_instance_generation_;
    }
    BehaviorRuntimeState runtime_state() const noexcept { return runtime_state_; }
    bool missing_type() const noexcept {
        return runtime_state_ == BehaviorRuntimeState::MissingType;
    }
    void resolve_runtime_type(bool available) noexcept;
    void set_runtime_state(BehaviorRuntimeState value) noexcept {
        runtime_state_ = value;
    }
    void reset_runtime_state() noexcept;

    std::unique_ptr<Component> clone() const override;

private:
    BehaviorTypeId type_id_;
    bool enabled_ = true;
    std::vector<SerializedBehaviorProperty> properties_;
    std::int32_t execution_order_ = 0;
    std::uint64_t runtime_instance_generation_ = 0;
    BehaviorRuntimeState runtime_state_ = BehaviorRuntimeState::MissingType;
};

bool behavior_property_value_equal(
    const BehaviorPropertyValue& left,
    const BehaviorPropertyValue& right) noexcept;

} // namespace sentwin::scene
