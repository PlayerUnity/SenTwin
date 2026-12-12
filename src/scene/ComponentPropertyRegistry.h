#pragma once

#include "ComponentProperty.h"
#include "GameObjectId.h"

#include <optional>
#include <string>

class Scene;

namespace sentwin::scene {

enum class ComponentPropertyAccessError : std::uint8_t {
    None,
    ObjectMissing,
    ComponentMissing,
    PropertyMissing,
    NotReadable,
    NotWritable,
    TypeMismatch,
    OutOfRange,
    InvalidValue,
};

struct ComponentPropertyAccessResult {
    bool success = false;
    bool changed = false;
    ComponentPropertyAccessError error_code =
        ComponentPropertyAccessError::None;
    std::string error;
    std::optional<ComponentPropertyValue> value;

    static ComponentPropertyAccessResult ok(
        std::optional<ComponentPropertyValue> value = std::nullopt,
        bool changed = false);
    static ComponentPropertyAccessResult failed(
        ComponentPropertyAccessError code,
        std::string message);
};

const ComponentPropertyDescriptor* find_property(
    ComponentType component_type,
    ComponentPropertyId property_id) noexcept;
ComponentPropertyAccessResult read_property(
    const Scene& scene,
    const GameObjectId& object_id,
    ComponentType component_type,
    ComponentPropertyId property_id);
ComponentPropertyAccessResult validate_property_value(
    const Scene& scene,
    const GameObjectId& object_id,
    ComponentType component_type,
    ComponentPropertyId property_id,
    const ComponentPropertyValue& value);
ComponentPropertyAccessResult write_property(
    Scene& scene,
    const GameObjectId& object_id,
    ComponentType component_type,
    ComponentPropertyId property_id,
    const ComponentPropertyValue& value,
    float equality_tolerance = component_property_default_tolerance);
bool notify_component_changed(
    Scene& scene,
    const GameObjectId& object_id,
    const ComponentPropertyDescriptor& property);

} // namespace sentwin::scene
