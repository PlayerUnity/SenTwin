#include "ComponentDescriptorRegistry.h"

#include <algorithm>
#include <array>

namespace sentwin::editor {
namespace {

constexpr std::array<ComponentType, 1> kRequiresTransform{
    ComponentType::Transform};
constexpr std::array<ComponentType, 2> kRequiresUiRect{
    ComponentType::Transform, ComponentType::UIRect};
constexpr std::array<ComponentType, 3> kRequiresUiButton{
    ComponentType::Transform, ComponentType::UIRect, ComponentType::UIImage};
constexpr std::array<ComponentType, 0> kNoComponentTypes{};
constexpr std::array<ComponentType, 1> kConflictsInputField{ComponentType::UIInputField};
constexpr std::array<ComponentType, 3> kConflictsFieldVisual{
    ComponentType::UIImage, ComponentType::UIText, ComponentType::UIButton};
constexpr std::array<ComponentType, 1> kConflictsBox{
    ComponentType::BoxCollider};
constexpr std::array<ComponentType, 1> kConflictsSphere{
    ComponentType::SphereCollider};

constexpr std::array<ComponentDescriptor, 18> kDescriptors{{
    {ComponentType::Transform, ComponentStableTypeId::Transform,
     "Transform", "Core", false, false, false,
     kNoComponentTypes, kNoComponentTypes},
    {ComponentType::Camera, ComponentStableTypeId::Camera,
     "Camera", "Rendering", true, true, false,
     kRequiresTransform, kNoComponentTypes},
    {ComponentType::DirectionalLight, ComponentStableTypeId::DirectionalLight,
     "Directional Light", "Lighting", true, true, false,
     kRequiresTransform, kNoComponentTypes},
    {ComponentType::PointLight, ComponentStableTypeId::PointLight,
     "Point Light", "Lighting", true, true, false,
     kRequiresTransform, kNoComponentTypes},
    {ComponentType::SpotLight, ComponentStableTypeId::SpotLight,
     "Spot Light", "Lighting", true, true, false,
     kRequiresTransform, kNoComponentTypes},
    {ComponentType::MeshRenderer, ComponentStableTypeId::MeshRenderer,
     "Mesh Renderer", "Rendering", true, true, false,
     kRequiresTransform, kNoComponentTypes},
    {ComponentType::Model, ComponentStableTypeId::Model,
     "Model", "Rendering", true, true, false,
     kRequiresTransform, kNoComponentTypes},
    {ComponentType::Behavior, ComponentStableTypeId::Behavior,
     "Behavior", "Scripting", true, true, false,
     kRequiresTransform, kNoComponentTypes},
    {ComponentType::Script, ComponentStableTypeId::Script,
     "C# Script", "Scripting", true, true, false,
     kRequiresTransform, kNoComponentTypes},
    {ComponentType::BoxCollider, ComponentStableTypeId::BoxCollider,
     "Box Collider", "Physics", true, true, false,
     kRequiresTransform, kConflictsSphere},
    {ComponentType::SphereCollider, ComponentStableTypeId::SphereCollider,
     "Sphere Collider", "Physics", true, true, false,
     kRequiresTransform, kConflictsBox},
    {ComponentType::Rigidbody, ComponentStableTypeId::Rigidbody,
     "Rigidbody", "Physics", true, true, false,
     kRequiresTransform, kNoComponentTypes},
    {ComponentType::UICanvas, ComponentStableTypeId::UICanvas,
     "UI Canvas", "UI", true, true, false,
     kRequiresTransform, kNoComponentTypes},
    {ComponentType::UIRect, ComponentStableTypeId::UIRect,
     "UI Rect", "UI", true, true, false,
     kRequiresTransform, kNoComponentTypes},
    {ComponentType::UIImage, ComponentStableTypeId::UIImage,
     "UI Image", "UI", true, true, false,
     kRequiresUiRect, kConflictsInputField},
    {ComponentType::UIText, ComponentStableTypeId::UIText,
     "UI Text", "UI", true, true, false,
     kRequiresUiRect, kConflictsInputField},
    {ComponentType::UIInputField, ComponentStableTypeId::UIInputField,
     "UI Input Field", "UI", true, true, false,
     kRequiresUiRect, kConflictsFieldVisual},
    {ComponentType::UIButton, ComponentStableTypeId::UIButton,
     "UI Button", "UI", true, true, false,
     kRequiresUiButton, kConflictsInputField},
}};

bool contains(std::span<const ComponentType> components,
              ComponentType type) noexcept {
    return std::ranges::find(components, type) != components.end();
}

} // namespace

const ComponentDescriptor* find_component_descriptor(
    ComponentType type) noexcept {
    const auto found = std::ranges::find(
        kDescriptors, type, &ComponentDescriptor::component_type);
    return found == kDescriptors.end() ? nullptr : &*found;
}

std::span<const ComponentDescriptor> component_descriptors() noexcept {
    return kDescriptors;
}

ComponentConstraintResult can_add_component(
    std::span<const ComponentType> existing_components,
    ComponentType type) noexcept {
    const ComponentDescriptor* descriptor = find_component_descriptor(type);
    if (!descriptor) return {ComponentConstraintCode::NotRegistered, type};
    if (!descriptor->addable) return {ComponentConstraintCode::NotAddable, type};
    if (!descriptor->allow_multiple && contains(existing_components, type))
        return {ComponentConstraintCode::AlreadyPresent, type};
    for (ComponentType dependency : descriptor->dependencies) {
        if (!contains(existing_components, dependency))
            return {ComponentConstraintCode::MissingDependency, dependency};
    }
    for (ComponentType conflict : descriptor->conflicts) {
        if (contains(existing_components, conflict))
            return {ComponentConstraintCode::Conflict, conflict};
    }
    return {};
}

ComponentConstraintResult can_remove_component(
    std::span<const ComponentType> existing_components,
    ComponentType type) noexcept {
    const ComponentDescriptor* descriptor = find_component_descriptor(type);
    if (!descriptor) return {ComponentConstraintCode::NotRegistered, type};
    if (!contains(existing_components, type))
        return {ComponentConstraintCode::ComponentMissing, type};
    if (!descriptor->removable)
        return {ComponentConstraintCode::NotRemovable, type};
    for (ComponentType existing : existing_components) {
        const ComponentDescriptor* dependent = find_component_descriptor(existing);
        if (!dependent) continue;
        if (std::ranges::find(dependent->dependencies, type) !=
            dependent->dependencies.end())
            return {ComponentConstraintCode::RequiredByOther, existing};
    }
    return {};
}

std::vector<const ComponentDescriptor*> enumerate_addable_components(
    std::span<const ComponentType> existing_components) {
    std::vector<const ComponentDescriptor*> result;
    result.reserve(kDescriptors.size());
    for (const ComponentDescriptor& descriptor : kDescriptors) {
        if (can_add_component(existing_components, descriptor.component_type)
                .allowed())
            result.push_back(&descriptor);
    }
    return result;
}

} // namespace sentwin::editor
