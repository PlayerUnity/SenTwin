#include "ComponentPropertyRegistry.h"

#include "CameraComponent.h"
#include "BehaviorComponent.h"
#include "DirectionalLightComponent.h"
#include "GameObject.h"
#include "MeshRendererComponent.h"
#include "ModelComponent.h"
#include "Scene.h"
#include "ColliderComponent.h"
#include "RigidbodyComponent.h"

#include <array>
#include <cmath>

namespace nexus::scene {
namespace {

constexpr std::array<ComponentPropertyEnumOption, 2> kRigidbodyMotionOptions{{
    {{ComponentPropertyEnumType::RigidbodyMotion, 0}, "Dynamic"},
    {{ComponentPropertyEnumType::RigidbodyMotion, 1}, "Kinematic"},
}};
constexpr std::array<ComponentPropertyEnumOption, 2> kRigidbodyInterpolationOptions{{
    {{ComponentPropertyEnumType::RigidbodyInterpolation, 0}, "None"},
    {{ComponentPropertyEnumType::RigidbodyInterpolation, 1}, "Interpolate"},
}};
constexpr std::array<ComponentPropertyEnumOption, 2> kRigidbodyCollisionOptions{{
    {{ComponentPropertyEnumType::RigidbodyCollisionDetection, 0}, "Discrete"},
    {{ComponentPropertyEnumType::RigidbodyCollisionDetection, 1}, "Continuous"},
}};

const std::array<ComponentPropertyDescriptor, 55> kProperties{{
    {ComponentPropertyId::CameraFieldOfViewDegrees, ComponentType::Camera,
     ComponentPropertyValueType::Float, "Field of View", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{1.0f},
                                 ComponentPropertyValue{179.0f}}, {},
     ComponentPropertyChangeImpact::SceneOnly |
         ComponentPropertyChangeImpact::RenderData |
         ComponentPropertyChangeImpact::Camera},
    {ComponentPropertyId::CameraNearPlane, ComponentType::Camera,
     ComponentPropertyValueType::Float, "Near Plane", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.001f},
                                 ComponentPropertyValue{10.0f}}, {},
     ComponentPropertyChangeImpact::SceneOnly |
         ComponentPropertyChangeImpact::RenderData |
         ComponentPropertyChangeImpact::Camera},
    {ComponentPropertyId::CameraFarPlane, ComponentType::Camera,
     ComponentPropertyValueType::Float, "Far Plane", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{10.0f},
                                 ComponentPropertyValue{1000000.0f}}, {},
     ComponentPropertyChangeImpact::SceneOnly |
         ComponentPropertyChangeImpact::RenderData |
         ComponentPropertyChangeImpact::Camera},
    {ComponentPropertyId::DirectionalLightColor,
     ComponentType::DirectionalLight, ComponentPropertyValueType::Vec3,
     "Color", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{glm::vec3(0.0f)},
                                 std::nullopt}, {},
     ComponentPropertyChangeImpact::SceneOnly |
         ComponentPropertyChangeImpact::RenderData |
         ComponentPropertyChangeImpact::Lighting},
    {ComponentPropertyId::DirectionalLightIntensity,
     ComponentType::DirectionalLight, ComponentPropertyValueType::Float,
     "Intensity", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.0f},
                                 ComponentPropertyValue{100.0f}}, {},
     ComponentPropertyChangeImpact::SceneOnly |
         ComponentPropertyChangeImpact::RenderData |
         ComponentPropertyChangeImpact::Lighting},
    {ComponentPropertyId::DirectionalLightCastShadows,
     ComponentType::DirectionalLight, ComponentPropertyValueType::Bool,
     "Cast Shadows", true, true, std::nullopt, {},
     ComponentPropertyChangeImpact::SceneOnly |
         ComponentPropertyChangeImpact::RenderData |
         ComponentPropertyChangeImpact::Lighting |
         ComponentPropertyChangeImpact::ShadowSettings},
    {ComponentPropertyId::DirectionalLightShadowStrength,
     ComponentType::DirectionalLight, ComponentPropertyValueType::Float,
     "Shadow Strength", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.0f},
                                 ComponentPropertyValue{1.0f}}, {},
     ComponentPropertyChangeImpact::SceneOnly |
         ComponentPropertyChangeImpact::RenderData |
         ComponentPropertyChangeImpact::Lighting |
         ComponentPropertyChangeImpact::ShadowSettings},
    {ComponentPropertyId::DirectionalLightShadowBias,
     ComponentType::DirectionalLight, ComponentPropertyValueType::Float,
     "Shadow Bias", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.0f},
                                 ComponentPropertyValue{0.1f}}, {},
     ComponentPropertyChangeImpact::SceneOnly |
         ComponentPropertyChangeImpact::RenderData |
         ComponentPropertyChangeImpact::Lighting |
         ComponentPropertyChangeImpact::ShadowSettings},
    {ComponentPropertyId::DirectionalLightShadowNormalBias,
     ComponentType::DirectionalLight, ComponentPropertyValueType::Float,
     "Shadow Normal Bias", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.0f},
                                 ComponentPropertyValue{1.0f}}, {},
     ComponentPropertyChangeImpact::SceneOnly |
         ComponentPropertyChangeImpact::RenderData |
         ComponentPropertyChangeImpact::Lighting |
         ComponentPropertyChangeImpact::ShadowSettings},
    {ComponentPropertyId::DirectionalLightShadowDistance,
     ComponentType::DirectionalLight, ComponentPropertyValueType::Float,
     "Shadow Distance", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.1f},
                                 ComponentPropertyValue{100000.0f}}, {},
     ComponentPropertyChangeImpact::SceneOnly |
         ComponentPropertyChangeImpact::RenderData |
         ComponentPropertyChangeImpact::Lighting |
         ComponentPropertyChangeImpact::ShadowSettings},
    {ComponentPropertyId::DirectionalLightShadowResolution,
     ComponentType::DirectionalLight, ComponentPropertyValueType::UInt32,
     "Shadow Resolution", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{std::uint32_t{1024}},
                                 ComponentPropertyValue{std::uint32_t{4096}}}, {},
     ComponentPropertyChangeImpact::SceneOnly |
         ComponentPropertyChangeImpact::RenderData |
         ComponentPropertyChangeImpact::Lighting |
         ComponentPropertyChangeImpact::ShadowSettings},
    {ComponentPropertyId::ModelReference, ComponentType::Model,
     ComponentPropertyValueType::AssetUuid, "Model", true, false,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::MeshRendererMeshReference,
     ComponentType::MeshRenderer, ComponentPropertyValueType::AssetUuid,
     "Mesh", true, false, std::nullopt, {},
     ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::MeshRendererMaterialReference,
     ComponentType::MeshRenderer, ComponentPropertyValueType::AssetUuid,
     "Material", true, false, std::nullopt, {},
     ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::BehaviorEnabled, ComponentType::Behavior,
     ComponentPropertyValueType::Bool, "Enabled", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::BehaviorAngularVelocity, ComponentType::Behavior,
     ComponentPropertyValueType::Vec3, "Angular Velocity", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::BehaviorUseLocalSpace, ComponentType::Behavior,
     ComponentPropertyValueType::Bool, "Use Local Space", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::BehaviorMoveSpeed, ComponentType::Behavior,
     ComponentPropertyValueType::Float, "Move Speed", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.0f}, std::nullopt},
     {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::BehaviorDirection, ComponentType::Behavior,
     ComponentPropertyValueType::Vec3, "Direction", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::BehaviorMoverLocalSpace, ComponentType::Behavior,
     ComponentPropertyValueType::Bool, "Local Space", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::BehaviorUseInputAxis, ComponentType::Behavior,
     ComponentPropertyValueType::Bool, "Use Input Axis", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::BehaviorSpawnOnStart, ComponentType::Behavior,
     ComponentPropertyValueType::Bool, "Spawn On Start", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::BehaviorSpawnInterval, ComponentType::Behavior,
     ComponentPropertyValueType::Float, "Spawn Interval", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.001f}, std::nullopt},
     {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::BehaviorMaxCount, ComponentType::Behavior,
     ComponentPropertyValueType::Int32, "Max Count", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{std::int32_t{0}},
                                 std::nullopt},
     {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::BoxColliderEnabled, ComponentType::BoxCollider,
     ComponentPropertyValueType::Bool, "Enabled", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::BoxColliderCenter, ComponentType::BoxCollider,
     ComponentPropertyValueType::Vec3, "Center", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::BoxColliderIsTrigger, ComponentType::BoxCollider,
     ComponentPropertyValueType::Bool, "Is Trigger", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::BoxColliderLayer, ComponentType::BoxCollider,
     ComponentPropertyValueType::UInt32, "Layer", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{std::uint32_t{0}},
         ComponentPropertyValue{std::uint32_t{31}}}, {},
     ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::BoxColliderContactEnabled, ComponentType::BoxCollider,
     ComponentPropertyValueType::Bool, "Contact Enabled", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::BoxColliderSize, ComponentType::BoxCollider,
     ComponentPropertyValueType::Vec3, "Size", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{glm::vec3(
         ColliderComponent::kMinimumExtent)}, std::nullopt}, {},
     ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::BoxColliderFriction, ComponentType::BoxCollider,
     ComponentPropertyValueType::Float, "Friction", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.0f}, ComponentPropertyValue{1.0f}},
     {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::BoxColliderRestitution, ComponentType::BoxCollider,
     ComponentPropertyValueType::Float, "Bounciness", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.0f}, ComponentPropertyValue{1.0f}},
     {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::SphereColliderEnabled, ComponentType::SphereCollider,
     ComponentPropertyValueType::Bool, "Enabled", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::SphereColliderCenter, ComponentType::SphereCollider,
     ComponentPropertyValueType::Vec3, "Center", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::SphereColliderIsTrigger, ComponentType::SphereCollider,
     ComponentPropertyValueType::Bool, "Is Trigger", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::SphereColliderLayer, ComponentType::SphereCollider,
     ComponentPropertyValueType::UInt32, "Layer", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{std::uint32_t{0}},
         ComponentPropertyValue{std::uint32_t{31}}}, {},
     ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::SphereColliderContactEnabled, ComponentType::SphereCollider,
     ComponentPropertyValueType::Bool, "Contact Enabled", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::SphereColliderRadius, ComponentType::SphereCollider,
     ComponentPropertyValueType::Float, "Radius", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{
         ColliderComponent::kMinimumExtent}, std::nullopt}, {},
     ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::SphereColliderFriction, ComponentType::SphereCollider,
     ComponentPropertyValueType::Float, "Friction", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.0f}, ComponentPropertyValue{1.0f}},
     {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::SphereColliderRestitution, ComponentType::SphereCollider,
     ComponentPropertyValueType::Float, "Bounciness", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.0f}, ComponentPropertyValue{1.0f}},
     {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::RigidbodyMotionType, ComponentType::Rigidbody,
     ComponentPropertyValueType::Enum, "Motion Type", true, true,
     std::nullopt, kRigidbodyMotionOptions, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::RigidbodyMass, ComponentType::Rigidbody,
     ComponentPropertyValueType::Float, "Mass", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.001f},
         ComponentPropertyValue{1000000.0f}}, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::RigidbodyUseGravity, ComponentType::Rigidbody,
     ComponentPropertyValueType::Bool, "Use Gravity", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::RigidbodyLinearDamping, ComponentType::Rigidbody,
     ComponentPropertyValueType::Float, "Linear Damping", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.0f},
         ComponentPropertyValue{1000.0f}}, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::RigidbodyAngularDamping, ComponentType::Rigidbody,
     ComponentPropertyValueType::Float, "Angular Damping", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.0f},
         ComponentPropertyValue{1000.0f}}, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::RigidbodyInitialLinearVelocity, ComponentType::Rigidbody,
     ComponentPropertyValueType::Vec3, "Initial Linear Velocity", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::RigidbodyInitialAngularVelocity, ComponentType::Rigidbody,
     ComponentPropertyValueType::Vec3, "Initial Angular Velocity", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::RigidbodyFreezeRotation, ComponentType::Rigidbody,
     ComponentPropertyValueType::Bool, "Freeze Rotation", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::RigidbodyEnabled, ComponentType::Rigidbody,
     ComponentPropertyValueType::Bool, "Enabled", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::RigidbodyAllowSleep, ComponentType::Rigidbody,
     ComponentPropertyValueType::Bool, "Allow Sleep", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::RigidbodyIsSleeping, ComponentType::Rigidbody,
     ComponentPropertyValueType::Bool, "Is Sleeping", true, false,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::RigidbodyInterpolation, ComponentType::Rigidbody,
     ComponentPropertyValueType::Enum, "Interpolation", true, true,
     std::nullopt, kRigidbodyInterpolationOptions, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::RigidbodyCollisionDetection, ComponentType::Rigidbody,
     ComponentPropertyValueType::Enum, "Collision Detection", true, true,
     std::nullopt, kRigidbodyCollisionOptions, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::RigidbodyMaxLinearVelocity, ComponentType::Rigidbody,
     ComponentPropertyValueType::Float, "Max Linear Velocity", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.001f}, ComponentPropertyValue{100000.0f}},
     {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::RigidbodyMaxAngularVelocity, ComponentType::Rigidbody,
     ComponentPropertyValueType::Float, "Max Angular Velocity", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.001f}, ComponentPropertyValue{100000.0f}},
     {}, ComponentPropertyChangeImpact::SceneOnly},
}};

const nexus::scene::SerializedBehaviorProperty* behavior_property(
    const BehaviorComponent& component, std::string_view id) {
    for (const auto& property : component.serialized_properties())
        if (property.property_id == id) return &property;
    return nullptr;
}

void set_behavior_property(
    BehaviorComponent& component, std::string id,
    BehaviorPropertyValue value) {
    for (auto& property : component.serialized_properties()) {
        if (property.property_id == id) {
            property.value = std::move(value);
            return;
        }
    }
    component.serialized_properties().push_back(
        {std::move(id), std::move(value)});
}

ComponentPropertyAccessResult locate(
    const Scene& scene,
    const GameObjectId& object_id,
    ComponentType component_type,
    ComponentPropertyId property_id,
    const GameObject*& object,
    const ComponentPropertyDescriptor*& property) {
    property = find_property(component_type, property_id);
    if (property == nullptr)
        return ComponentPropertyAccessResult::failed(
            ComponentPropertyAccessError::PropertyMissing,
            "Property is not registered for the requested component type");
    object = scene.game_object(object_id);
    if (object == nullptr)
        return ComponentPropertyAccessResult::failed(
            ComponentPropertyAccessError::ObjectMissing,
            "GameObject does not exist");
    if (object->component(component_type) == nullptr)
        return ComponentPropertyAccessResult::failed(
            ComponentPropertyAccessError::ComponentMissing,
            "GameObject does not contain the requested component");
    return ComponentPropertyAccessResult::ok();
}

bool finite(float value) noexcept { return std::isfinite(value); }
bool finite(const glm::vec3& value) noexcept {
    return finite(value.x) && finite(value.y) && finite(value.z);
}

bool in_range(
    const ComponentPropertyValue& value,
    const ComponentPropertyValueRange& range) {
    if (const auto* scalar = std::get_if<float>(&value)) {
        if (!finite(*scalar)) return false;
        if (range.minimum &&
            *scalar < std::get<float>(*range.minimum)) return false;
        if (range.maximum &&
            *scalar > std::get<float>(*range.maximum)) return false;
        return true;
    }
    if (const auto* vector = std::get_if<glm::vec3>(&value)) {
        if (!finite(*vector)) return false;
        if (range.minimum) {
            const glm::vec3 minimum = std::get<glm::vec3>(*range.minimum);
            if (glm::any(glm::lessThan(*vector, minimum))) return false;
        }
        if (range.maximum) {
            const glm::vec3 maximum = std::get<glm::vec3>(*range.maximum);
            if (glm::any(glm::greaterThan(*vector, maximum))) return false;
        }
        return true;
    }
    if (const auto* integer = std::get_if<std::uint32_t>(&value)) {
        if (range.minimum && *integer < std::get<std::uint32_t>(*range.minimum))
            return false;
        if (range.maximum && *integer > std::get<std::uint32_t>(*range.maximum))
            return false;
        return true;
    }
    return true;
}

} // namespace

ComponentPropertyAccessResult ComponentPropertyAccessResult::ok(
    std::optional<ComponentPropertyValue> value,
    bool changed) {
    return {true, changed, ComponentPropertyAccessError::None, {},
            std::move(value)};
}

ComponentPropertyAccessResult ComponentPropertyAccessResult::failed(
    ComponentPropertyAccessError code,
    std::string message) {
    return {false, false, code, std::move(message), std::nullopt};
}

const ComponentPropertyDescriptor* find_property(
    ComponentType component_type,
    ComponentPropertyId property_id) noexcept {
    for (const ComponentPropertyDescriptor& property : kProperties) {
        if (property.component_type == component_type &&
            property.id == property_id) return &property;
    }
    return nullptr;
}

ComponentPropertyAccessResult read_property(
    const Scene& scene,
    const GameObjectId& object_id,
    ComponentType component_type,
    ComponentPropertyId property_id) {
    const GameObject* object = nullptr;
    const ComponentPropertyDescriptor* property = nullptr;
    auto result = locate(
        scene, object_id, component_type, property_id, object, property);
    if (!result.success) return result;
    if (!property->readable)
        return ComponentPropertyAccessResult::failed(
            ComponentPropertyAccessError::NotReadable,
            "Property is not readable");

    switch (property_id) {
    case ComponentPropertyId::CameraFieldOfViewDegrees:
        return ComponentPropertyAccessResult::ok(
            object->component<CameraComponent>()->field_of_view_degrees());
    case ComponentPropertyId::CameraNearPlane:
        return ComponentPropertyAccessResult::ok(
            object->component<CameraComponent>()->near_plane());
    case ComponentPropertyId::CameraFarPlane:
        return ComponentPropertyAccessResult::ok(
            object->component<CameraComponent>()->far_plane());
    case ComponentPropertyId::DirectionalLightColor:
        return ComponentPropertyAccessResult::ok(
            object->component<DirectionalLightComponent>()->color());
    case ComponentPropertyId::DirectionalLightIntensity:
        return ComponentPropertyAccessResult::ok(
            object->component<DirectionalLightComponent>()->intensity());
    case ComponentPropertyId::DirectionalLightCastShadows:
        return ComponentPropertyAccessResult::ok(
            object->component<DirectionalLightComponent>()->cast_shadows());
    case ComponentPropertyId::DirectionalLightShadowStrength:
        return ComponentPropertyAccessResult::ok(
            object->component<DirectionalLightComponent>()->shadow_strength());
    case ComponentPropertyId::DirectionalLightShadowBias:
        return ComponentPropertyAccessResult::ok(
            object->component<DirectionalLightComponent>()->shadow_bias());
    case ComponentPropertyId::DirectionalLightShadowNormalBias:
        return ComponentPropertyAccessResult::ok(
            object->component<DirectionalLightComponent>()->shadow_normal_bias());
    case ComponentPropertyId::DirectionalLightShadowDistance:
        return ComponentPropertyAccessResult::ok(
            object->component<DirectionalLightComponent>()->shadow_distance());
    case ComponentPropertyId::DirectionalLightShadowResolution:
        return ComponentPropertyAccessResult::ok(
            object->component<DirectionalLightComponent>()->shadow_resolution());
    case ComponentPropertyId::ModelReference:
        return ComponentPropertyAccessResult::ok(ComponentAssetUuid{
            ComponentAssetReferenceKind::Model,
            object->component<ModelComponent>()->model_ref().uuid});
    case ComponentPropertyId::MeshRendererMeshReference:
        return ComponentPropertyAccessResult::ok(ComponentAssetUuid{
            ComponentAssetReferenceKind::Mesh,
            object->component<MeshRendererComponent>()->mesh().handle.uuid});
    case ComponentPropertyId::MeshRendererMaterialReference:
        return ComponentPropertyAccessResult::ok(ComponentAssetUuid{
            ComponentAssetReferenceKind::Material,
            object->component<MeshRendererComponent>()
                ->material_ref().handle.uuid});
    case ComponentPropertyId::BehaviorEnabled:
        return ComponentPropertyAccessResult::ok(
            object->component<BehaviorComponent>()->enabled());
    case ComponentPropertyId::BehaviorAngularVelocity: {
        const auto* value = behavior_property(
            *object->component<BehaviorComponent>(), "angular_velocity");
        const auto* velocity = value
            ? std::get_if<glm::vec3>(&value->value) : nullptr;
        return ComponentPropertyAccessResult::ok(velocity
            ? ComponentPropertyValue{*velocity}
            : ComponentPropertyValue{glm::vec3(0.0f, 45.0f, 0.0f)});
    }
    case ComponentPropertyId::BehaviorUseLocalSpace: {
        const auto* value = behavior_property(
            *object->component<BehaviorComponent>(), "use_local_space");
        const auto* local = value ? std::get_if<bool>(&value->value) : nullptr;
        return ComponentPropertyAccessResult::ok(local
            ? ComponentPropertyValue{*local}
            : ComponentPropertyValue{true});
    }
    case ComponentPropertyId::BehaviorMoveSpeed: {
        const auto* property = behavior_property(
            *object->component<BehaviorComponent>(), "move_speed");
        const auto* value = property ? std::get_if<float>(&property->value) : nullptr;
        return ComponentPropertyAccessResult::ok(value ? ComponentPropertyValue{*value}
                                                       : ComponentPropertyValue{1.0f});
    }
    case ComponentPropertyId::BehaviorDirection: {
        const auto* property = behavior_property(
            *object->component<BehaviorComponent>(), "direction");
        const auto* value = property ? std::get_if<glm::vec3>(&property->value) : nullptr;
        return ComponentPropertyAccessResult::ok(value ? ComponentPropertyValue{*value}
            : ComponentPropertyValue{glm::vec3(0.0f, 0.0f, 1.0f)});
    }
    case ComponentPropertyId::BehaviorMoverLocalSpace:
    case ComponentPropertyId::BehaviorUseInputAxis:
    case ComponentPropertyId::BehaviorSpawnOnStart: {
        const char* id = property_id == ComponentPropertyId::BehaviorMoverLocalSpace
            ? "local_space" : property_id == ComponentPropertyId::BehaviorUseInputAxis
            ? "use_input_axis" : "spawn_on_start";
        const auto* property = behavior_property(
            *object->component<BehaviorComponent>(), id);
        const auto* value = property ? std::get_if<bool>(&property->value) : nullptr;
        return ComponentPropertyAccessResult::ok(value ? ComponentPropertyValue{*value}
                                                       : ComponentPropertyValue{property_id != ComponentPropertyId::BehaviorUseInputAxis});
    }
    case ComponentPropertyId::BehaviorSpawnInterval: {
        const auto* property = behavior_property(
            *object->component<BehaviorComponent>(), "spawn_interval");
        const auto* value = property ? std::get_if<float>(&property->value) : nullptr;
        return ComponentPropertyAccessResult::ok(value ? ComponentPropertyValue{*value}
                                                       : ComponentPropertyValue{1.0f});
    }
    case ComponentPropertyId::BehaviorMaxCount: {
        const auto* property = behavior_property(
            *object->component<BehaviorComponent>(), "max_count");
        const auto* value = property ? std::get_if<std::int32_t>(&property->value) : nullptr;
        return ComponentPropertyAccessResult::ok(value ? ComponentPropertyValue{*value}
            : ComponentPropertyValue{std::int32_t{10}});
    }
    case ComponentPropertyId::BoxColliderEnabled:
        return ComponentPropertyAccessResult::ok(
            object->component<BoxColliderComponent>()->enabled());
    case ComponentPropertyId::BoxColliderCenter:
        return ComponentPropertyAccessResult::ok(
            object->component<BoxColliderComponent>()->center());
    case ComponentPropertyId::BoxColliderIsTrigger:
        return ComponentPropertyAccessResult::ok(
            object->component<BoxColliderComponent>()->is_trigger());
    case ComponentPropertyId::BoxColliderLayer:
        return ComponentPropertyAccessResult::ok(
            object->component<BoxColliderComponent>()->layer());
    case ComponentPropertyId::BoxColliderContactEnabled:
        return ComponentPropertyAccessResult::ok(
            object->component<BoxColliderComponent>()->contact_enabled());
    case ComponentPropertyId::BoxColliderSize:
        return ComponentPropertyAccessResult::ok(
            object->component<BoxColliderComponent>()->size());
    case ComponentPropertyId::BoxColliderFriction:
        return ComponentPropertyAccessResult::ok(object->component<BoxColliderComponent>()->friction());
    case ComponentPropertyId::BoxColliderRestitution:
        return ComponentPropertyAccessResult::ok(object->component<BoxColliderComponent>()->restitution());
    case ComponentPropertyId::SphereColliderEnabled:
        return ComponentPropertyAccessResult::ok(
            object->component<SphereColliderComponent>()->enabled());
    case ComponentPropertyId::SphereColliderCenter:
        return ComponentPropertyAccessResult::ok(
            object->component<SphereColliderComponent>()->center());
    case ComponentPropertyId::SphereColliderIsTrigger:
        return ComponentPropertyAccessResult::ok(
            object->component<SphereColliderComponent>()->is_trigger());
    case ComponentPropertyId::SphereColliderLayer:
        return ComponentPropertyAccessResult::ok(
            object->component<SphereColliderComponent>()->layer());
    case ComponentPropertyId::SphereColliderContactEnabled:
        return ComponentPropertyAccessResult::ok(
            object->component<SphereColliderComponent>()->contact_enabled());
    case ComponentPropertyId::SphereColliderRadius:
        return ComponentPropertyAccessResult::ok(
            object->component<SphereColliderComponent>()->radius());
    case ComponentPropertyId::SphereColliderFriction:
        return ComponentPropertyAccessResult::ok(object->component<SphereColliderComponent>()->friction());
    case ComponentPropertyId::SphereColliderRestitution:
        return ComponentPropertyAccessResult::ok(object->component<SphereColliderComponent>()->restitution());
    case ComponentPropertyId::RigidbodyMotionType:
        return ComponentPropertyAccessResult::ok(ComponentPropertyEnumValue{
            ComponentPropertyEnumType::RigidbodyMotion,
            object->component<RigidbodyComponent>()->motion_type() ==
                RigidbodyMotionType::Kinematic ? 1 : 0});
    case ComponentPropertyId::RigidbodyMass:
        return ComponentPropertyAccessResult::ok(object->component<RigidbodyComponent>()->mass());
    case ComponentPropertyId::RigidbodyUseGravity:
        return ComponentPropertyAccessResult::ok(object->component<RigidbodyComponent>()->use_gravity());
    case ComponentPropertyId::RigidbodyLinearDamping:
        return ComponentPropertyAccessResult::ok(object->component<RigidbodyComponent>()->linear_damping());
    case ComponentPropertyId::RigidbodyAngularDamping:
        return ComponentPropertyAccessResult::ok(object->component<RigidbodyComponent>()->angular_damping());
    case ComponentPropertyId::RigidbodyInitialLinearVelocity:
        return ComponentPropertyAccessResult::ok(object->component<RigidbodyComponent>()->initial_linear_velocity());
    case ComponentPropertyId::RigidbodyInitialAngularVelocity:
        return ComponentPropertyAccessResult::ok(object->component<RigidbodyComponent>()->initial_angular_velocity());
    case ComponentPropertyId::RigidbodyFreezeRotation:
        return ComponentPropertyAccessResult::ok(object->component<RigidbodyComponent>()->freeze_rotation());
    case ComponentPropertyId::RigidbodyEnabled:
        return ComponentPropertyAccessResult::ok(object->component<RigidbodyComponent>()->enabled());
    case ComponentPropertyId::RigidbodyAllowSleep:
        return ComponentPropertyAccessResult::ok(object->component<RigidbodyComponent>()->allow_sleep());
    case ComponentPropertyId::RigidbodyIsSleeping:
        return ComponentPropertyAccessResult::ok(object->component<RigidbodyComponent>()->is_sleeping());
    case ComponentPropertyId::RigidbodyInterpolation:
        return ComponentPropertyAccessResult::ok(ComponentPropertyEnumValue{
            ComponentPropertyEnumType::RigidbodyInterpolation,
            object->component<RigidbodyComponent>()->interpolation() == RigidbodyInterpolation::Interpolate ? 1 : 0});
    case ComponentPropertyId::RigidbodyCollisionDetection:
        return ComponentPropertyAccessResult::ok(ComponentPropertyEnumValue{
            ComponentPropertyEnumType::RigidbodyCollisionDetection,
            object->component<RigidbodyComponent>()->collision_detection() == RigidbodyCollisionDetection::Continuous ? 1 : 0});
    case ComponentPropertyId::RigidbodyMaxLinearVelocity:
        return ComponentPropertyAccessResult::ok(object->component<RigidbodyComponent>()->max_linear_velocity());
    case ComponentPropertyId::RigidbodyMaxAngularVelocity:
        return ComponentPropertyAccessResult::ok(object->component<RigidbodyComponent>()->max_angular_velocity());
    }
    return ComponentPropertyAccessResult::failed(
        ComponentPropertyAccessError::PropertyMissing,
        "Property has no reader");
}

ComponentPropertyAccessResult validate_property_value(
    const Scene& scene,
    const GameObjectId& object_id,
    ComponentType component_type,
    ComponentPropertyId property_id,
    const ComponentPropertyValue& value) {
    const GameObject* object = nullptr;
    const ComponentPropertyDescriptor* property = nullptr;
    auto result = locate(
        scene, object_id, component_type, property_id, object, property);
    if (!result.success) return result;
    if (!property->writable)
        return ComponentPropertyAccessResult::failed(
            ComponentPropertyAccessError::NotWritable,
            "Property is read-only in the current registry");
    if (component_property_value_type(value) != property->value_type)
        return ComponentPropertyAccessResult::failed(
            ComponentPropertyAccessError::TypeMismatch,
            "Property value type does not match its descriptor");
    if (property->value_range &&
        !in_range(value, *property->value_range))
        return ComponentPropertyAccessResult::failed(
            ComponentPropertyAccessError::OutOfRange,
            "Property value is outside its supported range");

    if (component_type == ComponentType::Camera) {
        const CameraComponent* camera = object->component<CameraComponent>();
        const float scalar = std::get<float>(value);
        if ((property_id == ComponentPropertyId::CameraNearPlane &&
             scalar >= camera->far_plane()) ||
            (property_id == ComponentPropertyId::CameraFarPlane &&
             scalar <= camera->near_plane())) {
            return ComponentPropertyAccessResult::failed(
                ComponentPropertyAccessError::InvalidValue,
                "Camera near plane must be less than its far plane");
        }
    }
    if (property_id == ComponentPropertyId::DirectionalLightShadowResolution &&
        !DirectionalLightComponent::valid_shadow_resolution(
            std::get<std::uint32_t>(value)))
        return ComponentPropertyAccessResult::failed(
            ComponentPropertyAccessError::InvalidValue,
            "Shadow resolution must be 1024, 2048, or 4096");
    if ((property_id == ComponentPropertyId::BoxColliderCenter ||
         property_id == ComponentPropertyId::SphereColliderCenter) &&
        !ColliderComponent::finite(std::get<glm::vec3>(value)))
        return ComponentPropertyAccessResult::failed(
            ComponentPropertyAccessError::InvalidValue,
            "Collider Center must contain finite values");
    if (property_id == ComponentPropertyId::RigidbodyMotionType) {
        const auto motion = std::get<ComponentPropertyEnumValue>(value);
        if (motion.type != ComponentPropertyEnumType::RigidbodyMotion ||
            (motion.value != 0 && motion.value != 1))
            return ComponentPropertyAccessResult::failed(
                ComponentPropertyAccessError::InvalidValue, "Invalid Rigidbody Motion Type");
    }
    if (property_id == ComponentPropertyId::RigidbodyInterpolation ||
        property_id == ComponentPropertyId::RigidbodyCollisionDetection) {
        const auto choice = std::get<ComponentPropertyEnumValue>(value);
        const auto expected = property_id == ComponentPropertyId::RigidbodyInterpolation
            ? ComponentPropertyEnumType::RigidbodyInterpolation
            : ComponentPropertyEnumType::RigidbodyCollisionDetection;
        if (choice.type != expected || (choice.value != 0 && choice.value != 1))
            return ComponentPropertyAccessResult::failed(
                ComponentPropertyAccessError::InvalidValue, "Invalid Rigidbody enum value");
    }
    if ((property_id == ComponentPropertyId::RigidbodyInitialLinearVelocity ||
         property_id == ComponentPropertyId::RigidbodyInitialAngularVelocity) &&
        !RigidbodyComponent::finite(std::get<glm::vec3>(value)))
        return ComponentPropertyAccessResult::failed(
            ComponentPropertyAccessError::InvalidValue, "Rigidbody velocity must be finite");
    return ComponentPropertyAccessResult::ok();
}

ComponentPropertyAccessResult write_property(
    Scene& scene,
    const GameObjectId& object_id,
    ComponentType component_type,
    ComponentPropertyId property_id,
    const ComponentPropertyValue& value) {
    auto validation = validate_property_value(
        scene, object_id, component_type, property_id, value);
    if (!validation.success) return validation;
    const ComponentPropertyDescriptor* property =
        find_property(component_type, property_id);
    auto before = read_property(
        scene, object_id, component_type, property_id);
    if (!before.success) return before;
    if (component_property_values_equal(*before.value, value))
        return ComponentPropertyAccessResult::ok(before.value, false);

    GameObject* object = scene.game_object(object_id);
    switch (property_id) {
    case ComponentPropertyId::CameraFieldOfViewDegrees:
        object->component<CameraComponent>()->set_field_of_view_degrees(
            std::get<float>(value));
        break;
    case ComponentPropertyId::CameraNearPlane:
        object->component<CameraComponent>()->set_near_plane(
            std::get<float>(value));
        break;
    case ComponentPropertyId::CameraFarPlane:
        object->component<CameraComponent>()->set_far_plane(
            std::get<float>(value));
        break;
    case ComponentPropertyId::DirectionalLightColor:
        object->component<DirectionalLightComponent>()->set_color(
            std::get<glm::vec3>(value));
        break;
    case ComponentPropertyId::DirectionalLightIntensity:
        object->component<DirectionalLightComponent>()->set_intensity(
            std::get<float>(value));
        break;
    case ComponentPropertyId::DirectionalLightCastShadows:
        object->component<DirectionalLightComponent>()->set_cast_shadows(
            std::get<bool>(value));
        break;
    case ComponentPropertyId::DirectionalLightShadowStrength:
        object->component<DirectionalLightComponent>()->set_shadow_strength(
            std::get<float>(value));
        break;
    case ComponentPropertyId::DirectionalLightShadowBias:
        object->component<DirectionalLightComponent>()->set_shadow_bias(
            std::get<float>(value));
        break;
    case ComponentPropertyId::DirectionalLightShadowNormalBias:
        object->component<DirectionalLightComponent>()->set_shadow_normal_bias(
            std::get<float>(value));
        break;
    case ComponentPropertyId::DirectionalLightShadowDistance:
        object->component<DirectionalLightComponent>()->set_shadow_distance(
            std::get<float>(value));
        break;
    case ComponentPropertyId::DirectionalLightShadowResolution:
        object->component<DirectionalLightComponent>()->set_shadow_resolution(
            std::get<std::uint32_t>(value));
        break;
    case ComponentPropertyId::BehaviorEnabled:
        object->component<BehaviorComponent>()->set_enabled(
            std::get<bool>(value));
        break;
    case ComponentPropertyId::BehaviorAngularVelocity:
        set_behavior_property(*object->component<BehaviorComponent>(),
            "angular_velocity", std::get<glm::vec3>(value));
        break;
    case ComponentPropertyId::BehaviorUseLocalSpace:
        set_behavior_property(*object->component<BehaviorComponent>(),
            "use_local_space", std::get<bool>(value));
        break;
    case ComponentPropertyId::BehaviorMoveSpeed:
        set_behavior_property(*object->component<BehaviorComponent>(),
            "move_speed", std::get<float>(value));
        break;
    case ComponentPropertyId::BehaviorDirection:
        set_behavior_property(*object->component<BehaviorComponent>(),
            "direction", std::get<glm::vec3>(value));
        break;
    case ComponentPropertyId::BehaviorMoverLocalSpace:
        set_behavior_property(*object->component<BehaviorComponent>(),
            "local_space", std::get<bool>(value));
        break;
    case ComponentPropertyId::BehaviorUseInputAxis:
        set_behavior_property(*object->component<BehaviorComponent>(),
            "use_input_axis", std::get<bool>(value));
        break;
    case ComponentPropertyId::BehaviorSpawnOnStart:
        set_behavior_property(*object->component<BehaviorComponent>(),
            "spawn_on_start", std::get<bool>(value));
        break;
    case ComponentPropertyId::BehaviorSpawnInterval:
        set_behavior_property(*object->component<BehaviorComponent>(),
            "spawn_interval", std::get<float>(value));
        break;
    case ComponentPropertyId::BehaviorMaxCount:
        set_behavior_property(*object->component<BehaviorComponent>(),
            "max_count", std::get<std::int32_t>(value));
        break;
    case ComponentPropertyId::BoxColliderEnabled:
        object->component<BoxColliderComponent>()->set_enabled(std::get<bool>(value));
        break;
    case ComponentPropertyId::BoxColliderCenter:
        object->component<BoxColliderComponent>()->set_center(std::get<glm::vec3>(value));
        break;
    case ComponentPropertyId::BoxColliderIsTrigger:
        object->component<BoxColliderComponent>()->set_is_trigger(std::get<bool>(value));
        break;
    case ComponentPropertyId::BoxColliderLayer:
        object->component<BoxColliderComponent>()->set_layer(std::get<std::uint32_t>(value));
        break;
    case ComponentPropertyId::BoxColliderContactEnabled:
        object->component<BoxColliderComponent>()->set_contact_enabled(std::get<bool>(value));
        break;
    case ComponentPropertyId::BoxColliderSize:
        object->component<BoxColliderComponent>()->set_size(std::get<glm::vec3>(value));
        break;
    case ComponentPropertyId::BoxColliderFriction:
        object->component<BoxColliderComponent>()->set_friction(std::get<float>(value));
        break;
    case ComponentPropertyId::BoxColliderRestitution:
        object->component<BoxColliderComponent>()->set_restitution(std::get<float>(value));
        break;
    case ComponentPropertyId::SphereColliderEnabled:
        object->component<SphereColliderComponent>()->set_enabled(std::get<bool>(value));
        break;
    case ComponentPropertyId::SphereColliderCenter:
        object->component<SphereColliderComponent>()->set_center(std::get<glm::vec3>(value));
        break;
    case ComponentPropertyId::SphereColliderIsTrigger:
        object->component<SphereColliderComponent>()->set_is_trigger(std::get<bool>(value));
        break;
    case ComponentPropertyId::SphereColliderLayer:
        object->component<SphereColliderComponent>()->set_layer(std::get<std::uint32_t>(value));
        break;
    case ComponentPropertyId::SphereColliderContactEnabled:
        object->component<SphereColliderComponent>()->set_contact_enabled(std::get<bool>(value));
        break;
    case ComponentPropertyId::SphereColliderRadius:
        object->component<SphereColliderComponent>()->set_radius(std::get<float>(value));
        break;
    case ComponentPropertyId::SphereColliderFriction:
        object->component<SphereColliderComponent>()->set_friction(std::get<float>(value));
        break;
    case ComponentPropertyId::SphereColliderRestitution:
        object->component<SphereColliderComponent>()->set_restitution(std::get<float>(value));
        break;
    case ComponentPropertyId::RigidbodyMotionType:
        object->component<RigidbodyComponent>()->set_motion_type(
            std::get<ComponentPropertyEnumValue>(value).value == 0
                ? RigidbodyMotionType::Dynamic : RigidbodyMotionType::Kinematic);
        break;
    case ComponentPropertyId::RigidbodyMass:
        object->component<RigidbodyComponent>()->set_mass(std::get<float>(value));
        break;
    case ComponentPropertyId::RigidbodyUseGravity:
        object->component<RigidbodyComponent>()->set_use_gravity(std::get<bool>(value));
        break;
    case ComponentPropertyId::RigidbodyLinearDamping:
        object->component<RigidbodyComponent>()->set_linear_damping(std::get<float>(value));
        break;
    case ComponentPropertyId::RigidbodyAngularDamping:
        object->component<RigidbodyComponent>()->set_angular_damping(std::get<float>(value));
        break;
    case ComponentPropertyId::RigidbodyInitialLinearVelocity:
        object->component<RigidbodyComponent>()->set_initial_linear_velocity(std::get<glm::vec3>(value));
        break;
    case ComponentPropertyId::RigidbodyInitialAngularVelocity:
        object->component<RigidbodyComponent>()->set_initial_angular_velocity(std::get<glm::vec3>(value));
        break;
    case ComponentPropertyId::RigidbodyFreezeRotation:
        object->component<RigidbodyComponent>()->set_freeze_rotation(std::get<bool>(value));
        break;
    case ComponentPropertyId::RigidbodyEnabled:
        object->component<RigidbodyComponent>()->set_enabled(std::get<bool>(value));
        break;
    case ComponentPropertyId::RigidbodyAllowSleep:
        object->component<RigidbodyComponent>()->set_allow_sleep(std::get<bool>(value));
        break;
    case ComponentPropertyId::RigidbodyInterpolation:
        object->component<RigidbodyComponent>()->set_interpolation(
            std::get<ComponentPropertyEnumValue>(value).value == 0
                ? RigidbodyInterpolation::None : RigidbodyInterpolation::Interpolate);
        break;
    case ComponentPropertyId::RigidbodyCollisionDetection:
        object->component<RigidbodyComponent>()->set_collision_detection(
            std::get<ComponentPropertyEnumValue>(value).value == 0
                ? RigidbodyCollisionDetection::Discrete : RigidbodyCollisionDetection::Continuous);
        break;
    case ComponentPropertyId::RigidbodyMaxLinearVelocity:
        object->component<RigidbodyComponent>()->set_max_linear_velocity(std::get<float>(value));
        break;
    case ComponentPropertyId::RigidbodyMaxAngularVelocity:
        object->component<RigidbodyComponent>()->set_max_angular_velocity(std::get<float>(value));
        break;
    default:
        return ComponentPropertyAccessResult::failed(
            ComponentPropertyAccessError::NotWritable,
            "Resource references require the resource switching workflow");
    }
    notify_component_changed(scene, object_id, *property);
    return ComponentPropertyAccessResult::ok(value, true);
}

bool notify_component_changed(
    Scene& scene,
    const GameObjectId& object_id,
    const ComponentPropertyDescriptor& property) {
    return scene.notify_component_changed(
        object_id, property.component_type, property.change_impact);
}

} // namespace nexus::scene
