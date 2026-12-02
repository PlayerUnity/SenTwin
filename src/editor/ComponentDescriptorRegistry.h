#pragma once

#include "../scene/Component.h"

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace sentwin::editor {

// Stable serialized/editor identity. Explicit values must never follow UI labels.
enum class ComponentStableTypeId : std::uint32_t {
    Transform = 0x00010001,
    MeshRenderer = 0x00020001,
    Model = 0x00030001,
    Camera = 0x00040001,
    DirectionalLight = 0x00050001,
    Behavior = 0x00060001,
    Script = 0x00070001,
    BoxCollider = 0x00080001,
    SphereCollider = 0x00090001,
    Rigidbody = 0x000A0001,
    UICanvas = 0x000B0001,
    UIRect = 0x000C0001,
    UIImage = 0x000D0001,
    UIText = 0x000E0001,
    UIButton = 0x000F0001,
    UIInputField = 0x00100001,
    PointLight = 0x00110001,
    SpotLight = 0x00120001,
};

struct ComponentDescriptor {
    ComponentType component_type = ComponentType::Unknown;
    ComponentStableTypeId stable_type_id = ComponentStableTypeId::Transform;
    std::string_view display_name;
    std::string_view category;
    bool addable = false;
    bool removable = false;
    bool allow_multiple = false;
    std::span<const ComponentType> dependencies;
    std::span<const ComponentType> conflicts;
};

enum class ComponentConstraintCode : std::uint8_t {
    Allowed,
    AlreadyPresent,
    ComponentMissing,
    NotRegistered,
    NotAddable,
    NotRemovable,
    MissingDependency,
    Conflict,
    RequiredByOther,
};

struct ComponentConstraintResult {
    ComponentConstraintCode code = ComponentConstraintCode::Allowed;
    ComponentType related_type = ComponentType::Unknown;

    [[nodiscard]] bool allowed() const noexcept {
        return code == ComponentConstraintCode::Allowed;
    }
};

const ComponentDescriptor* find_component_descriptor(ComponentType type) noexcept;
std::span<const ComponentDescriptor> component_descriptors() noexcept;

// Pure rule evaluation: callers own object lookup and provide current types.
ComponentConstraintResult can_add_component(
    std::span<const ComponentType> existing_components,
    ComponentType type) noexcept;
ComponentConstraintResult can_remove_component(
    std::span<const ComponentType> existing_components,
    ComponentType type) noexcept;
std::vector<const ComponentDescriptor*> enumerate_addable_components(
    std::span<const ComponentType> existing_components);

} // namespace sentwin::editor
