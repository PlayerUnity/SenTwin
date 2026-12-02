#include "../../src/editor/ComponentDescriptorRegistry.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <type_traits>

namespace {
bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}
bool contains(
    const std::vector<const sentwin::editor::ComponentDescriptor*>& values,
    ComponentType type) {
    return std::ranges::any_of(values, [type](const auto* descriptor) {
        return descriptor && descriptor->component_type == type;
    });
}
} // namespace

int main() {
    using namespace sentwin::editor;
    bool passed = true;
    static_assert(!std::is_pointer_v<ComponentDescriptor>);
    static_assert(static_cast<std::uint32_t>(
        ComponentStableTypeId::Camera) == 0x00040001);

    passed &= require(component_descriptors().size() == 18,
        "Registry must contain the registered component set including UI Button");
    constexpr std::array transform_for_ui{ComponentType::Transform};
    constexpr std::array transform_rect{ComponentType::Transform,
        ComponentType::UIRect};
    constexpr std::array transform_rect_image{ComponentType::Transform,
        ComponentType::UIRect, ComponentType::UIImage};
    passed &= require(can_add_component(transform_for_ui, ComponentType::UIImage).code ==
            ComponentConstraintCode::MissingDependency &&
        can_add_component(transform_rect, ComponentType::UIImage).allowed() &&
        can_add_component(transform_rect_image, ComponentType::UIImage).code ==
            ComponentConstraintCode::AlreadyPresent &&
        can_remove_component(transform_rect_image, ComponentType::UIImage).allowed() &&
        can_remove_component(transform_rect_image, ComponentType::UIRect).code ==
            ComponentConstraintCode::RequiredByOther,
        "UI Image requires a Rect and must reject duplicate components");
    constexpr std::array transform_rect_text{ComponentType::Transform,
        ComponentType::UIRect, ComponentType::UIText};
    passed &= require(can_add_component(transform_for_ui, ComponentType::UIText).code ==
            ComponentConstraintCode::MissingDependency &&
        can_add_component(transform_rect, ComponentType::UIText).allowed() &&
        can_add_component(transform_rect_text, ComponentType::UIText).code ==
            ComponentConstraintCode::AlreadyPresent &&
        can_remove_component(transform_rect_text, ComponentType::UIRect).code ==
            ComponentConstraintCode::RequiredByOther,
        "UI Text requires a Rect and must reject duplicate components");
    constexpr std::array transform_rect_image_button{ComponentType::Transform,
        ComponentType::UIRect, ComponentType::UIImage, ComponentType::UIButton};
    passed &= require(can_add_component(transform_rect, ComponentType::UIButton).code ==
            ComponentConstraintCode::MissingDependency &&
        can_add_component(transform_rect_image, ComponentType::UIButton).allowed() &&
        can_add_component(transform_rect_image_button, ComponentType::UIButton).code ==
            ComponentConstraintCode::AlreadyPresent &&
        can_remove_component(transform_rect_image_button, ComponentType::UIImage).code ==
            ComponentConstraintCode::RequiredByOther,
        "UI Button requires Image and must reject duplicate components");
    constexpr std::array transform_only{ComponentType::Transform};
    constexpr std::array transform_body{ComponentType::Transform,
        ComponentType::Rigidbody};
    passed &= require(can_add_component(transform_only,
            ComponentType::Rigidbody).allowed() &&
            can_add_component(transform_body,
                ComponentType::Rigidbody).code == ComponentConstraintCode::AlreadyPresent &&
            can_remove_component(transform_body, ComponentType::Rigidbody).allowed() &&
            find_component_descriptor(ComponentType::Rigidbody)->stable_type_id ==
                ComponentStableTypeId::Rigidbody,
        "Rigidbody descriptor or duplicate rules failed");
    constexpr std::array transform_box{
        ComponentType::Transform, ComponentType::BoxCollider};
    constexpr std::array transform_sphere{
        ComponentType::Transform, ComponentType::SphereCollider};
    passed &= require(can_add_component(transform_box,
            ComponentType::SphereCollider).code == ComponentConstraintCode::Conflict &&
            can_add_component(transform_sphere,
            ComponentType::BoxCollider).code == ComponentConstraintCode::Conflict &&
            can_add_component(transform_box,
            ComponentType::BoxCollider).code == ComponentConstraintCode::AlreadyPresent,
        "Collider duplicate or mutual-exclusion rule failed");
    const ComponentDescriptor* camera =
        find_component_descriptor(ComponentType::Camera);
    passed &= require(camera && camera->display_name == "Camera" &&
        camera->category == "Rendering" && camera->addable &&
        camera->removable && !camera->allow_multiple,
        "Camera descriptor metadata is invalid");
    passed &= require(camera && camera->dependencies.size() == 1 &&
        camera->dependencies.front() == ComponentType::Transform,
        "Camera Transform dependency is missing");
    const ComponentDescriptor* script =
        find_component_descriptor(ComponentType::Script);
    passed &= require(script && script->stable_type_id ==
            ComponentStableTypeId::Script && script->category == "Scripting" &&
            script->addable && script->removable && !script->allow_multiple,
        "Script descriptor metadata is invalid");
    const ComponentDescriptor* behavior =
        find_component_descriptor(ComponentType::Behavior);
    passed &= require(behavior && behavior->stable_type_id ==
            ComponentStableTypeId::Behavior &&
            behavior->display_name == "Behavior" &&
            behavior->category == "Scripting" && behavior->addable &&
            behavior->removable && !behavior->allow_multiple,
        "Behavior descriptor metadata is invalid");

    const ComponentDescriptor* mesh =
        find_component_descriptor(ComponentType::MeshRenderer);
    const ComponentDescriptor* model =
        find_component_descriptor(ComponentType::Model);
    passed &= require(mesh && model && mesh->conflicts.empty() &&
        model->conflicts.empty(),
        "MeshRenderer and Model were incorrectly marked as conflicting");

    constexpr std::array only_transform{ComponentType::Transform};
    constexpr std::array transform_camera{
        ComponentType::Transform, ComponentType::Camera};
    passed &= require(can_add_component(
        only_transform, ComponentType::Camera).allowed(),
        "Camera was not addable with its Transform dependency");
    passed &= require(can_add_component(
        std::span<const ComponentType>{}, ComponentType::Camera).code ==
            ComponentConstraintCode::MissingDependency,
        "Missing Transform dependency was not rejected");
    passed &= require(can_add_component(
        only_transform, ComponentType::Transform).code ==
            ComponentConstraintCode::NotAddable,
        "Mandatory Transform was addable");
    passed &= require(can_add_component(
        transform_camera, ComponentType::Camera).code ==
            ComponentConstraintCode::AlreadyPresent,
        "Duplicate component was not rejected");
    passed &= require(can_remove_component(
        transform_camera, ComponentType::Transform).code ==
            ComponentConstraintCode::NotRemovable,
        "Mandatory Transform was removable");
    passed &= require(can_remove_component(
        transform_camera, ComponentType::Camera).allowed(),
        "Existing Camera was not removable");
    passed &= require(can_remove_component(
        only_transform, ComponentType::Camera).code ==
            ComponentConstraintCode::ComponentMissing,
        "Missing component was not rejected");

    const auto addable = enumerate_addable_components(transform_camera);
    passed &= require(!contains(addable, ComponentType::Transform) &&
        !contains(addable, ComponentType::Camera) &&
        contains(addable, ComponentType::DirectionalLight) &&
        contains(addable, ComponentType::MeshRenderer) &&
        contains(addable, ComponentType::Model) &&
        contains(addable, ComponentType::Behavior) &&
        contains(addable, ComponentType::Script),
        "Addable component enumeration is incorrect");
    passed &= require(can_add_component(
        only_transform, ComponentType::Script).allowed(),
        "Script descriptor was not addable");
    return passed ? 0 : 1;
}
