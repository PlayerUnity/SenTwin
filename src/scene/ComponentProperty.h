#pragma once

#include "Component.h"
#include "ComponentPropertyId.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>

namespace sentwin::scene {

enum class ComponentAssetReferenceKind : std::uint8_t {
    Mesh,
    Material,
    Model,
    Texture,
};

struct ComponentAssetUuid {
    ComponentAssetReferenceKind kind = ComponentAssetReferenceKind::Mesh;
    std::string uuid;

    bool operator==(const ComponentAssetUuid&) const = default;
};

// Add a named entry only when a real serialized component enum property is
// introduced. The enum type travels with the value, preventing cross-enum
// integer comparisons.
enum class ComponentPropertyEnumType : std::uint32_t {
    Invalid = 0,
    RigidbodyMotion = 1,
    RigidbodyInterpolation = 2,
    RigidbodyCollisionDetection = 3,
    UICanvasScaleMode = 4,
    UITextHorizontalAlign = 5,
    UITextVerticalAlign = 6,
    UICanvasRenderMode = 7,
    UICanvasWorldPointerMode = 8,
};

struct ComponentPropertyEnumValue {
    ComponentPropertyEnumType type = ComponentPropertyEnumType::Invalid;
    std::int32_t value = 0;

    bool operator==(const ComponentPropertyEnumValue&) const = default;
};

using ComponentPropertyValue = std::variant<
    bool,
    std::int32_t,
    std::uint32_t,
    float,
    glm::vec2,
    glm::vec3,
    glm::vec4,
    std::string,
    ComponentPropertyEnumValue,
    ComponentAssetUuid>;

enum class ComponentPropertyValueType : std::uint8_t {
    Bool,
    Int32,
    UInt32,
    Float,
    Vec2,
    Vec3,
    Vec4,
    String,
    Enum,
    AssetUuid,
};

enum class ComponentPropertyChangeImpact : std::uint32_t {
    None = 0,
    SceneOnly = 1u << 0,
    RenderData = 1u << 1,
    RenderProxy = 1u << 2,
    Bounds = 1u << 3,
    Picking = 1u << 4,
    Visibility = 1u << 5,
    Material = 1u << 6,
    Pipeline = 1u << 7,
    Camera = 1u << 8,
    Lighting = 1u << 9,
    ShadowSettings = 1u << 10,
    LocalLighting = 1u << 11,
};

constexpr ComponentPropertyChangeImpact operator|(
    ComponentPropertyChangeImpact left,
    ComponentPropertyChangeImpact right) noexcept {
    return static_cast<ComponentPropertyChangeImpact>(
        static_cast<std::uint32_t>(left) |
        static_cast<std::uint32_t>(right));
}

constexpr bool has_change_impact(
    ComponentPropertyChangeImpact impacts,
    ComponentPropertyChangeImpact impact) noexcept {
    return (static_cast<std::uint32_t>(impacts) &
            static_cast<std::uint32_t>(impact)) != 0;
}

struct ComponentPropertyValueRange {
    std::optional<ComponentPropertyValue> minimum;
    std::optional<ComponentPropertyValue> maximum;
};

struct ComponentPropertyEnumOption {
    ComponentPropertyEnumValue value;
    std::string_view display_name;
};

inline constexpr std::uint32_t kComponentPropertySchemaVersion = 1;

struct ComponentPropertyDescriptor {
    ComponentPropertyId id;
    ComponentType component_type;
    ComponentPropertyValueType value_type;
    std::string_view display_name;
    bool readable = true;
    bool writable = false;
    std::optional<ComponentPropertyValueRange> value_range;
    std::span<const ComponentPropertyEnumOption> enum_options;
    ComponentPropertyChangeImpact change_impact =
        ComponentPropertyChangeImpact::SceneOnly;
    std::uint32_t version = kComponentPropertySchemaVersion;
};

ComponentPropertyValueType component_property_value_type(
    const ComponentPropertyValue& value) noexcept;
inline constexpr float component_property_default_tolerance = 1.0e-5f;
bool component_property_values_equal(
    const ComponentPropertyValue& left,
    const ComponentPropertyValue& right,
    float tolerance = component_property_default_tolerance) noexcept;
std::string component_property_value_debug_string(
    const ComponentPropertyValue& value);
} // namespace sentwin::scene
