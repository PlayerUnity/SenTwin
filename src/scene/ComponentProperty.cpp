#include "ComponentProperty.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <type_traits>

namespace sentwin::scene {
namespace {

bool close(float left, float right, float tolerance) noexcept {
    if (left == right) return true;
    const float scale = std::max({1.0f, std::abs(left), std::abs(right)});
    return std::abs(left - right) <= tolerance * scale;
}

template <glm::length_t Length>
bool close(
    const glm::vec<Length, float, glm::defaultp>& left,
    const glm::vec<Length, float, glm::defaultp>& right,
    float tolerance) noexcept {
    for (glm::length_t index = 0; index < Length; ++index) {
        if (!close(left[index], right[index], tolerance)) return false;
    }
    return true;
}

const char* asset_kind_name(ComponentAssetReferenceKind kind) noexcept {
    switch (kind) {
    case ComponentAssetReferenceKind::Mesh: return "Mesh";
    case ComponentAssetReferenceKind::Material: return "Material";
    case ComponentAssetReferenceKind::Model: return "Model";
    case ComponentAssetReferenceKind::Texture: return "Texture";
    }
    return "Unknown";
}

template <typename Vector>
void append_vector(std::ostringstream& stream, const Vector& value) {
    stream << '(';
    for (glm::length_t index = 0; index < value.length(); ++index) {
        if (index != 0) stream << ", ";
        stream << value[index];
    }
    stream << ')';
}

} // namespace

ComponentPropertyValueType component_property_value_type(
    const ComponentPropertyValue& value) noexcept {
    return std::visit([](const auto& item) {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, bool>)
            return ComponentPropertyValueType::Bool;
        else if constexpr (std::is_same_v<T, std::int32_t>)
            return ComponentPropertyValueType::Int32;
        else if constexpr (std::is_same_v<T, std::uint32_t>)
            return ComponentPropertyValueType::UInt32;
        else if constexpr (std::is_same_v<T, float>)
            return ComponentPropertyValueType::Float;
        else if constexpr (std::is_same_v<T, glm::vec2>)
            return ComponentPropertyValueType::Vec2;
        else if constexpr (std::is_same_v<T, glm::vec3>)
            return ComponentPropertyValueType::Vec3;
        else if constexpr (std::is_same_v<T, glm::vec4>)
            return ComponentPropertyValueType::Vec4;
        else if constexpr (std::is_same_v<T, std::string>)
            return ComponentPropertyValueType::String;
        else if constexpr (std::is_same_v<T, ComponentPropertyEnumValue>)
            return ComponentPropertyValueType::Enum;
        else
            return ComponentPropertyValueType::AssetUuid;
    }, value);
}

bool component_property_values_equal(
    const ComponentPropertyValue& left,
    const ComponentPropertyValue& right,
    float tolerance) noexcept {
    if (left.index() != right.index() || tolerance < 0.0f) return false;
    return std::visit(
        [tolerance](const auto& left_value, const auto& right_value) {
            using Left = std::decay_t<decltype(left_value)>;
            using Right = std::decay_t<decltype(right_value)>;
            if constexpr (!std::is_same_v<Left, Right>) {
                return false;
            } else if constexpr (
                std::is_same_v<Left, float> ||
                std::is_same_v<Left, glm::vec2> ||
                std::is_same_v<Left, glm::vec3> ||
                std::is_same_v<Left, glm::vec4>) {
                return close(left_value, right_value, tolerance);
            } else {
                return left_value == right_value;
            }
        },
        left, right);
}

std::string component_property_value_debug_string(
    const ComponentPropertyValue& value) {
    std::ostringstream stream;
    stream << std::setprecision(7);
    std::visit([&stream](const auto& item) {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, bool>) {
            stream << (item ? "true" : "false");
        } else if constexpr (
            std::is_same_v<T, glm::vec2> ||
            std::is_same_v<T, glm::vec3> ||
            std::is_same_v<T, glm::vec4>) {
            append_vector(stream, item);
        } else if constexpr (std::is_same_v<T, std::string>) {
            stream << std::quoted(item);
        } else if constexpr (std::is_same_v<T, ComponentPropertyEnumValue>) {
            stream << "Enum(type=" << static_cast<std::uint32_t>(item.type)
                   << ", value=" << item.value << ')';
        } else if constexpr (std::is_same_v<T, ComponentAssetUuid>) {
            stream << asset_kind_name(item.kind) << "Uuid(" << item.uuid << ')';
        } else {
            stream << item;
        }
    }, value);
    return stream.str();
}

} // namespace sentwin::scene
