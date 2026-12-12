#include "ComponentPropertyRegistry.h"

#include "CameraComponent.h"
#include "BehaviorComponent.h"
#include "DirectionalLightComponent.h"
#include "PointLightComponent.h"
#include "SpotLightComponent.h"
#include "LocalShadowProperties.h"
#include "GameObject.h"
#include "MeshRendererComponent.h"
#include "ModelComponent.h"
#include "Scene.h"
#include "ColliderComponent.h"
#include "RigidbodyComponent.h"
#include "UICanvasComponent.h"
#include "UIRectComponent.h"
#include "UIImageComponent.h"
#include "UITextComponent.h"
#include "UIButtonComponent.h"
#include "UIInputFieldComponent.h"

#include <array>
#include <cmath>

namespace sentwin::scene {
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
constexpr std::array<ComponentPropertyEnumOption, 2> kUICanvasScaleModeOptions{{
    {{ComponentPropertyEnumType::UICanvasScaleMode, 0}, "Constant Pixel Size"},
    {{ComponentPropertyEnumType::UICanvasScaleMode, 1}, "Scale With Screen Size"},
}};
constexpr std::array<ComponentPropertyEnumOption, 2> kUICanvasRenderModeOptions{{
    {{ComponentPropertyEnumType::UICanvasRenderMode, 0}, "Screen Space Overlay"},
    {{ComponentPropertyEnumType::UICanvasRenderMode, 1}, "World Space"},
}};
constexpr std::array<ComponentPropertyEnumOption, 3> kUITextHorizontalOptions{{
    {{ComponentPropertyEnumType::UITextHorizontalAlign, 0}, "Left"},
    {{ComponentPropertyEnumType::UITextHorizontalAlign, 1}, "Center"},
    {{ComponentPropertyEnumType::UITextHorizontalAlign, 2}, "Right"},
}};
constexpr std::array<ComponentPropertyEnumOption, 3> kUITextVerticalOptions{{
    {{ComponentPropertyEnumType::UITextVerticalAlign, 0}, "Top"},
    {{ComponentPropertyEnumType::UITextVerticalAlign, 1}, "Middle"},
    {{ComponentPropertyEnumType::UITextVerticalAlign, 2}, "Bottom"},
}};

void apply_input_field_property(sentwin::runtime::ui::UiInputFieldData& data,
    ComponentPropertyId id, const ComponentPropertyValue& value) {
    switch (id) {
    case ComponentPropertyId::UIInputFieldEnabled: data.enabled = std::get<bool>(value); break;
    case ComponentPropertyId::UIInputFieldInteractable: data.interactable = std::get<bool>(value); break;
    case ComponentPropertyId::UIInputFieldReadOnly: data.read_only = std::get<bool>(value); break;
    case ComponentPropertyId::UIInputFieldPassword: data.password = std::get<bool>(value); break;
    case ComponentPropertyId::UIInputFieldAllowPasswordPaste: data.allow_password_paste = std::get<bool>(value); break;
    case ComponentPropertyId::UIInputFieldInitialText: data.initial_text = std::get<std::string>(value); break;
    case ComponentPropertyId::UIInputFieldPlaceholder: data.placeholder = std::get<std::string>(value); break;
    case ComponentPropertyId::UIInputFieldMaxGraphemes: data.max_graphemes = std::get<std::uint32_t>(value); break;
    case ComponentPropertyId::UIInputFieldFontSize: data.font_size = std::get<float>(value); break;
    case ComponentPropertyId::UIInputFieldPadding: data.padding = std::get<float>(value); break;
    case ComponentPropertyId::UIInputFieldTextColor: {
        const auto c = std::get<glm::vec4>(value); data.text_color = {c.r,c.g,c.b,c.a}; break;
    }
    case ComponentPropertyId::UIInputFieldBackgroundColor: {
        const auto c = std::get<glm::vec4>(value); data.background_color = {c.r,c.g,c.b,c.a}; break;
    }
    default: break;
    }
}

constexpr std::array<ComponentPropertyEnumOption, 2> kUIWorldPointerOptions{{
    {{ComponentPropertyEnumType::UICanvasWorldPointerMode, 0}, "Disabled"},
    {{ComponentPropertyEnumType::UICanvasWorldPointerMode, 1}, "Collider Blocking (MVP)"},
}};
const std::array<ComponentPropertyDescriptor, 123> kProperties{{
    {ComponentPropertyId::PointLightCastShadows, ComponentType::PointLight, ComponentPropertyValueType::Bool, "Cast Shadows",true,true,std::nullopt,{},ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting},
    {ComponentPropertyId::PointLightShadowStrength, ComponentType::PointLight, ComponentPropertyValueType::Float, "Shadow Strength",true,true,std::nullopt,{},ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting},
    {ComponentPropertyId::PointLightShadowBias, ComponentType::PointLight, ComponentPropertyValueType::Float, "Shadow Bias",true,true,std::nullopt,{},ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting},
    {ComponentPropertyId::PointLightShadowNormalBias, ComponentType::PointLight, ComponentPropertyValueType::Float, "Shadow Normal Bias",true,true,std::nullopt,{},ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting},
    {ComponentPropertyId::PointLightShadowResolution, ComponentType::PointLight, ComponentPropertyValueType::UInt32, "Shadow Resolution",true,true,std::nullopt,{},ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting},
    {ComponentPropertyId::SpotLightCastShadows, ComponentType::SpotLight, ComponentPropertyValueType::Bool, "Cast Shadows",true,true,std::nullopt,{},ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting},
    {ComponentPropertyId::SpotLightShadowStrength, ComponentType::SpotLight, ComponentPropertyValueType::Float, "Shadow Strength",true,true,std::nullopt,{},ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting},
    {ComponentPropertyId::SpotLightShadowBias, ComponentType::SpotLight, ComponentPropertyValueType::Float, "Shadow Bias",true,true,std::nullopt,{},ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting},
    {ComponentPropertyId::SpotLightShadowNormalBias, ComponentType::SpotLight, ComponentPropertyValueType::Float, "Shadow Normal Bias",true,true,std::nullopt,{},ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting},
    {ComponentPropertyId::SpotLightShadowResolution, ComponentType::SpotLight, ComponentPropertyValueType::UInt32, "Shadow Resolution",true,true,std::nullopt,{},ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting},
    {ComponentPropertyId::PointLightColor, ComponentType::PointLight,
     ComponentPropertyValueType::Vec3, "Linear RGB", true, true, std::nullopt, {},
     ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting},
    {ComponentPropertyId::PointLightIntensity, ComponentType::PointLight,
     ComponentPropertyValueType::Float, "Intensity", true, true, std::nullopt, {},
     ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting},
    {ComponentPropertyId::PointLightRange, ComponentType::PointLight,
     ComponentPropertyValueType::Float, "Range", true, true, std::nullopt, {},
     ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting},
    {ComponentPropertyId::SpotLightColor, ComponentType::SpotLight,
     ComponentPropertyValueType::Vec3, "Linear RGB", true, true, std::nullopt, {},
     ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting},
    {ComponentPropertyId::SpotLightIntensity, ComponentType::SpotLight,
     ComponentPropertyValueType::Float, "Intensity", true, true, std::nullopt, {},
     ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting},
    {ComponentPropertyId::SpotLightRange, ComponentType::SpotLight,
     ComponentPropertyValueType::Float, "Range", true, true, std::nullopt, {},
     ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting},
    {ComponentPropertyId::SpotLightAngles, ComponentType::SpotLight,
     ComponentPropertyValueType::Vec2, "Inner / Outer Spot Angle", true, true, std::nullopt, {},
     ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting},
    {ComponentPropertyId::UIInputFieldAllowPasswordPaste, ComponentType::UIInputField,
     ComponentPropertyValueType::Bool, "Allow Password Paste", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIInputFieldEnabled, ComponentType::UIInputField,
     ComponentPropertyValueType::Bool, "Enabled", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIInputFieldInteractable, ComponentType::UIInputField,
     ComponentPropertyValueType::Bool, "Interactable", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIInputFieldReadOnly, ComponentType::UIInputField,
     ComponentPropertyValueType::Bool, "Read Only", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIInputFieldPassword, ComponentType::UIInputField,
     ComponentPropertyValueType::Bool, "Password", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIInputFieldInitialText, ComponentType::UIInputField,
     ComponentPropertyValueType::String, "Initial Text", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIInputFieldPlaceholder, ComponentType::UIInputField,
     ComponentPropertyValueType::String, "Placeholder", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIInputFieldMaxGraphemes, ComponentType::UIInputField,
     ComponentPropertyValueType::UInt32, "Maximum Graphemes", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIInputFieldFontSize, ComponentType::UIInputField,
     ComponentPropertyValueType::Float, "Font Size", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIInputFieldPadding, ComponentType::UIInputField,
     ComponentPropertyValueType::Float, "Padding", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIInputFieldTextColor, ComponentType::UIInputField,
     ComponentPropertyValueType::Vec4, "Text Color", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIInputFieldBackgroundColor, ComponentType::UIInputField,
     ComponentPropertyValueType::Vec4, "Background Color", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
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
    {ComponentPropertyId::UICanvasEnabled, ComponentType::UICanvas,
     ComponentPropertyValueType::Bool, "Enabled", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UICanvasReferenceResolution, ComponentType::UICanvas,
     ComponentPropertyValueType::Vec2, "Reference Resolution", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UICanvasScaleMode, ComponentType::UICanvas,
     ComponentPropertyValueType::Enum, "Scale Mode", true, true,
     std::nullopt, kUICanvasScaleModeOptions, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UICanvasMatchWidthOrHeight, ComponentType::UICanvas,
     ComponentPropertyValueType::Float, "Match Width Or Height", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.0f}, ComponentPropertyValue{1.0f}},
     {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UICanvasSortOrder, ComponentType::UICanvas,
     ComponentPropertyValueType::Int32, "Sort Order", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UICanvasRenderMode, ComponentType::UICanvas,
     ComponentPropertyValueType::Enum, "Render Mode", true, true,
     std::nullopt, kUICanvasRenderModeOptions, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UICanvasWorldSize, ComponentType::UICanvas,
     ComponentPropertyValueType::Vec2, "World Size (UI Units)", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UICanvasWorldPivot, ComponentType::UICanvas,
     ComponentPropertyValueType::Vec2, "World Pivot", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UICanvasWorldUnitsPerUiUnit, ComponentType::UICanvas,
     ComponentPropertyValueType::Float, "World Units Per UI Unit", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{1e-6f}, ComponentPropertyValue{1000.f}},
     {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UICanvasWorldPointerMode, ComponentType::UICanvas,
     ComponentPropertyValueType::Enum, "World Pointer", true, true,
     std::nullopt, kUIWorldPointerOptions, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIRectEnabled, ComponentType::UIRect,
     ComponentPropertyValueType::Bool, "Enabled", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIRectAnchorMin, ComponentType::UIRect,
     ComponentPropertyValueType::Vec2, "Anchor Min", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIRectAnchorMax, ComponentType::UIRect,
     ComponentPropertyValueType::Vec2, "Anchor Max", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIRectPivot, ComponentType::UIRect,
     ComponentPropertyValueType::Vec2, "Pivot", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIRectAnchoredPosition, ComponentType::UIRect,
     ComponentPropertyValueType::Vec2, "Anchored Position", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIRectSizeDelta, ComponentType::UIRect,
     ComponentPropertyValueType::Vec2, "Size Delta", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIRectMinimumSize, ComponentType::UIRect,
     ComponentPropertyValueType::Vec2, "Minimum Size", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIRectRotation, ComponentType::UIRect,
     ComponentPropertyValueType::Float, "Rotation (degrees)", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIImageEnabled, ComponentType::UIImage,
     ComponentPropertyValueType::Bool, "Enabled", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIImageColor, ComponentType::UIImage,
     ComponentPropertyValueType::Vec4, "Color", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIImageOpacity, ComponentType::UIImage,
     ComponentPropertyValueType::Float, "Opacity", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{0.0f}, ComponentPropertyValue{1.0f}},
     {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIImageRaycastTarget, ComponentType::UIImage,
     ComponentPropertyValueType::Bool, "Raycast Target", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIImageTextureReference, ComponentType::UIImage,
     ComponentPropertyValueType::AssetUuid, "Texture", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIImageMaintainAspect, ComponentType::UIImage,
     ComponentPropertyValueType::Bool, "Maintain Aspect", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UITextEnabled, ComponentType::UIText,
     ComponentPropertyValueType::Bool, "Enabled", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UITextContent, ComponentType::UIText,
     ComponentPropertyValueType::String, "Text", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UITextFontUuid, ComponentType::UIText,
     ComponentPropertyValueType::String, "Font UUID", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UITextFontSize, ComponentType::UIText,
     ComponentPropertyValueType::Float, "Font Size", true, true,
     ComponentPropertyValueRange{ComponentPropertyValue{1.0f}, ComponentPropertyValue{256.0f}},
     {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UITextColor, ComponentType::UIText,
     ComponentPropertyValueType::Vec4, "Color", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UITextHorizontalAlign, ComponentType::UIText,
     ComponentPropertyValueType::Enum, "Horizontal Align", true, true,
     std::nullopt, kUITextHorizontalOptions, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UITextVerticalAlign, ComponentType::UIText,
     ComponentPropertyValueType::Enum, "Vertical Align", true, true,
     std::nullopt, kUITextVerticalOptions, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UITextWrap, ComponentType::UIText,
     ComponentPropertyValueType::Bool, "Wrap", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UITextClip, ComponentType::UIText,
     ComponentPropertyValueType::Bool, "Clip", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIButtonEnabled, ComponentType::UIButton,
     ComponentPropertyValueType::Bool, "Enabled", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIButtonInteractable, ComponentType::UIButton,
     ComponentPropertyValueType::Bool, "Interactable", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIButtonNormalColor, ComponentType::UIButton,
     ComponentPropertyValueType::Vec4, "Normal Color", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIButtonHoveredColor, ComponentType::UIButton,
     ComponentPropertyValueType::Vec4, "Hovered Color", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIButtonPressedColor, ComponentType::UIButton,
     ComponentPropertyValueType::Vec4, "Pressed Color", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
    {ComponentPropertyId::UIButtonDisabledColor, ComponentType::UIButton,
     ComponentPropertyValueType::Vec4, "Disabled Color", true, true,
     std::nullopt, {}, ComponentPropertyChangeImpact::SceneOnly},
}};

const sentwin::scene::SerializedBehaviorProperty* behavior_property(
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
glm::vec2 to_glm(sentwin::runtime::ui::UiVec2 value) noexcept {
    return {value.x, value.y};
}
sentwin::runtime::ui::UiVec2 to_ui(glm::vec2 value) noexcept {
    return {value.x, value.y};
}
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

    if(local_shadow_field(property_id)>=0) {
        const auto& shadow=component_type==ComponentType::PointLight ? object->component<PointLightComponent>()->data().shadow : object->component<SpotLightComponent>()->data().shadow;
        return ComponentPropertyAccessResult::ok(read_local_shadow(shadow,property_id));
    }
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
    case ComponentPropertyId::PointLightColor:
        return ComponentPropertyAccessResult::ok(object->component<PointLightComponent>()->data().color);
    case ComponentPropertyId::PointLightIntensity:
        return ComponentPropertyAccessResult::ok(object->component<PointLightComponent>()->data().intensity);
    case ComponentPropertyId::PointLightRange:
        return ComponentPropertyAccessResult::ok(object->component<PointLightComponent>()->data().range);
    case ComponentPropertyId::SpotLightColor:
        return ComponentPropertyAccessResult::ok(object->component<SpotLightComponent>()->data().color);
    case ComponentPropertyId::SpotLightIntensity:
        return ComponentPropertyAccessResult::ok(object->component<SpotLightComponent>()->data().intensity);
    case ComponentPropertyId::SpotLightRange:
        return ComponentPropertyAccessResult::ok(object->component<SpotLightComponent>()->data().range);
    case ComponentPropertyId::SpotLightAngles: {
        const auto& data = object->component<SpotLightComponent>()->data();
        return ComponentPropertyAccessResult::ok(glm::vec2(data.inner_spot_angle, data.outer_spot_angle));
    }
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
    case ComponentPropertyId::UICanvasEnabled:
        return ComponentPropertyAccessResult::ok(object->component<UICanvasComponent>()->data().enabled);
    case ComponentPropertyId::UICanvasReferenceResolution:
        return ComponentPropertyAccessResult::ok(to_glm(object->component<UICanvasComponent>()->data().reference_resolution));
    case ComponentPropertyId::UICanvasScaleMode:
        return ComponentPropertyAccessResult::ok(ComponentPropertyEnumValue{
            ComponentPropertyEnumType::UICanvasScaleMode,
            static_cast<std::int32_t>(object->component<UICanvasComponent>()->data().scale_mode)});
    case ComponentPropertyId::UICanvasMatchWidthOrHeight:
        return ComponentPropertyAccessResult::ok(object->component<UICanvasComponent>()->data().match_width_or_height);
    case ComponentPropertyId::UICanvasSortOrder:
        return ComponentPropertyAccessResult::ok(object->component<UICanvasComponent>()->data().sort_order);
    case ComponentPropertyId::UICanvasRenderMode:
        return ComponentPropertyAccessResult::ok(ComponentPropertyEnumValue{ComponentPropertyEnumType::UICanvasRenderMode,
            static_cast<int>(object->component<UICanvasComponent>()->data().render_mode)});
    case ComponentPropertyId::UICanvasWorldSize:
        return ComponentPropertyAccessResult::ok(to_glm(object->component<UICanvasComponent>()->data().world_size));
    case ComponentPropertyId::UICanvasWorldPivot:
        return ComponentPropertyAccessResult::ok(to_glm(object->component<UICanvasComponent>()->data().world_pivot));
    case ComponentPropertyId::UICanvasWorldUnitsPerUiUnit:
        return ComponentPropertyAccessResult::ok(object->component<UICanvasComponent>()->data().world_units_per_ui_unit);
    case ComponentPropertyId::UICanvasWorldPointerMode:
        return ComponentPropertyAccessResult::ok(ComponentPropertyEnumValue{ComponentPropertyEnumType::UICanvasWorldPointerMode,
            static_cast<int>(object->component<UICanvasComponent>()->data().world_pointer_mode)});
    case ComponentPropertyId::UIRectEnabled:
        return ComponentPropertyAccessResult::ok(object->component<UIRectComponent>()->data().enabled);
    case ComponentPropertyId::UIRectAnchorMin:
        return ComponentPropertyAccessResult::ok(to_glm(object->component<UIRectComponent>()->data().anchor_min));
    case ComponentPropertyId::UIRectAnchorMax:
        return ComponentPropertyAccessResult::ok(to_glm(object->component<UIRectComponent>()->data().anchor_max));
    case ComponentPropertyId::UIRectPivot:
        return ComponentPropertyAccessResult::ok(to_glm(object->component<UIRectComponent>()->data().pivot));
    case ComponentPropertyId::UIRectAnchoredPosition:
        return ComponentPropertyAccessResult::ok(to_glm(object->component<UIRectComponent>()->data().anchored_position));
    case ComponentPropertyId::UIRectSizeDelta:
        return ComponentPropertyAccessResult::ok(to_glm(object->component<UIRectComponent>()->data().size_delta));
    case ComponentPropertyId::UIRectMinimumSize:
        return ComponentPropertyAccessResult::ok(to_glm(object->component<UIRectComponent>()->data().minimum_size));
    case ComponentPropertyId::UIRectRotation:
        return ComponentPropertyAccessResult::ok(object->component<UIRectComponent>()->data().rotation_degrees);
    case ComponentPropertyId::UIImageEnabled:
        return ComponentPropertyAccessResult::ok(object->component<UIImageComponent>()->data().enabled);
    case ComponentPropertyId::UIImageColor: {
        const auto& c = object->component<UIImageComponent>()->data().color;
        return ComponentPropertyAccessResult::ok(glm::vec4(c.r, c.g, c.b, c.a));
    }
    case ComponentPropertyId::UIImageOpacity:
        return ComponentPropertyAccessResult::ok(object->component<UIImageComponent>()->data().opacity);
    case ComponentPropertyId::UIImageRaycastTarget:
        return ComponentPropertyAccessResult::ok(object->component<UIImageComponent>()->data().raycast_target);
    case ComponentPropertyId::UIImageTextureReference:
        return ComponentPropertyAccessResult::ok(ComponentAssetUuid{
            ComponentAssetReferenceKind::Texture,
            object->component<UIImageComponent>()->data().texture_ref.uuid});
    case ComponentPropertyId::UIImageMaintainAspect:
        return ComponentPropertyAccessResult::ok(object->component<UIImageComponent>()->data().maintain_aspect);
    case ComponentPropertyId::UITextEnabled:
        return ComponentPropertyAccessResult::ok(object->component<UITextComponent>()->data().enabled);
    case ComponentPropertyId::UIInputFieldEnabled:
        return ComponentPropertyAccessResult::ok(object->component<UIInputFieldComponent>()->data().enabled);
    case ComponentPropertyId::UIInputFieldInteractable:
        return ComponentPropertyAccessResult::ok(object->component<UIInputFieldComponent>()->data().interactable);
    case ComponentPropertyId::UIInputFieldReadOnly:
        return ComponentPropertyAccessResult::ok(object->component<UIInputFieldComponent>()->data().read_only);
    case ComponentPropertyId::UIInputFieldPassword:
        return ComponentPropertyAccessResult::ok(object->component<UIInputFieldComponent>()->data().password);
    case ComponentPropertyId::UIInputFieldAllowPasswordPaste:
        return ComponentPropertyAccessResult::ok(object->component<UIInputFieldComponent>()->data().allow_password_paste);
    case ComponentPropertyId::UIInputFieldInitialText:
        return ComponentPropertyAccessResult::ok(object->component<UIInputFieldComponent>()->data().initial_text);
    case ComponentPropertyId::UIInputFieldPlaceholder:
        return ComponentPropertyAccessResult::ok(object->component<UIInputFieldComponent>()->data().placeholder);
    case ComponentPropertyId::UIInputFieldMaxGraphemes:
        return ComponentPropertyAccessResult::ok(object->component<UIInputFieldComponent>()->data().max_graphemes);
    case ComponentPropertyId::UIInputFieldFontSize:
        return ComponentPropertyAccessResult::ok(object->component<UIInputFieldComponent>()->data().font_size);
    case ComponentPropertyId::UIInputFieldPadding:
        return ComponentPropertyAccessResult::ok(object->component<UIInputFieldComponent>()->data().padding);
    case ComponentPropertyId::UIInputFieldTextColor: {
        const auto& c = object->component<UIInputFieldComponent>()->data().text_color;
        return ComponentPropertyAccessResult::ok(glm::vec4(c.r,c.g,c.b,c.a));
    }
    case ComponentPropertyId::UIInputFieldBackgroundColor: {
        const auto& c = object->component<UIInputFieldComponent>()->data().background_color;
        return ComponentPropertyAccessResult::ok(glm::vec4(c.r,c.g,c.b,c.a));
    }
    case ComponentPropertyId::UITextContent:
        return ComponentPropertyAccessResult::ok(object->component<UITextComponent>()->data().utf8_text);
    case ComponentPropertyId::UITextFontUuid:
        return ComponentPropertyAccessResult::ok(object->component<UITextComponent>()->data().font_ref.uuid);
    case ComponentPropertyId::UITextFontSize:
        return ComponentPropertyAccessResult::ok(object->component<UITextComponent>()->data().font_size);
    case ComponentPropertyId::UITextColor: {
        const auto& c = object->component<UITextComponent>()->data().color;
        return ComponentPropertyAccessResult::ok(glm::vec4(c.r, c.g, c.b, c.a));
    }
    case ComponentPropertyId::UITextHorizontalAlign:
        return ComponentPropertyAccessResult::ok(ComponentPropertyEnumValue{
            ComponentPropertyEnumType::UITextHorizontalAlign,
            static_cast<std::int32_t>(object->component<UITextComponent>()->data().horizontal_align)});
    case ComponentPropertyId::UITextVerticalAlign:
        return ComponentPropertyAccessResult::ok(ComponentPropertyEnumValue{
            ComponentPropertyEnumType::UITextVerticalAlign,
            static_cast<std::int32_t>(object->component<UITextComponent>()->data().vertical_align)});
    case ComponentPropertyId::UITextWrap:
        return ComponentPropertyAccessResult::ok(object->component<UITextComponent>()->data().wrap);
    case ComponentPropertyId::UITextClip:
        return ComponentPropertyAccessResult::ok(object->component<UITextComponent>()->data().clip);
    case ComponentPropertyId::UIButtonEnabled:
        return ComponentPropertyAccessResult::ok(object->component<UIButtonComponent>()->data().enabled);
    case ComponentPropertyId::UIButtonInteractable:
        return ComponentPropertyAccessResult::ok(object->component<UIButtonComponent>()->data().interactable);
    case ComponentPropertyId::UIButtonNormalColor:
    case ComponentPropertyId::UIButtonHoveredColor:
    case ComponentPropertyId::UIButtonPressedColor:
    case ComponentPropertyId::UIButtonDisabledColor: {
        const auto index = static_cast<std::size_t>(property_id) -
            static_cast<std::size_t>(ComponentPropertyId::UIButtonNormalColor);
        const auto& c = object->component<UIButtonComponent>()->data().state_colors[index];
        return ComponentPropertyAccessResult::ok(glm::vec4(c.r, c.g, c.b, c.a));
    }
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

    if (property_id == ComponentPropertyId::UIImageTextureReference) {
        const auto& reference = std::get<ComponentAssetUuid>(value);
        if (reference.kind != ComponentAssetReferenceKind::Texture)
            return ComponentPropertyAccessResult::failed(
                ComponentPropertyAccessError::TypeMismatch,
                "UI Image resource slot only accepts Texture UUIDs");
        if (!reference.uuid.empty()) {
            const auto* entry = scene.asset_manager().asset_registry().find_by_uuid(
                reference.uuid);
            if (!entry) entry = scene.asset_manager().artifact_registry().find_by_uuid(
                reference.uuid);
            if (entry && entry->type != sentwin::assets::AssetType::Texture)
                return ComponentPropertyAccessResult::failed(
                    ComponentPropertyAccessError::TypeMismatch,
                    "UI Image resource UUID resolves to a non-Texture asset");
        }
    }

    if (component_type == ComponentType::PointLight || component_type == ComponentType::SpotLight) {
        bool valid = false;
        if (component_type == ComponentType::PointLight) {
            auto data = object->component<PointLightComponent>()->data();
            if (property_id == ComponentPropertyId::PointLightColor) data.color = std::get<glm::vec3>(value);
            if (property_id == ComponentPropertyId::PointLightIntensity) data.intensity = std::get<float>(value);
            if (property_id == ComponentPropertyId::PointLightRange) data.range = std::get<float>(value);
            if(local_shadow_field(property_id)>=0 && !set_local_shadow(data.shadow,property_id,value))
                return ComponentPropertyAccessResult::failed(ComponentPropertyAccessError::InvalidValue,"Invalid local shadow configuration");
            valid = valid_local_light(data);
        } else {
            auto data = object->component<SpotLightComponent>()->data();
            if (property_id == ComponentPropertyId::SpotLightColor) data.color = std::get<glm::vec3>(value);
            if (property_id == ComponentPropertyId::SpotLightIntensity) data.intensity = std::get<float>(value);
            if (property_id == ComponentPropertyId::SpotLightRange) data.range = std::get<float>(value);
            if(local_shadow_field(property_id)>=0 && !set_local_shadow(data.shadow,property_id,value))
                return ComponentPropertyAccessResult::failed(ComponentPropertyAccessError::InvalidValue,"Invalid local shadow configuration");
            if (property_id == ComponentPropertyId::SpotLightAngles) {
                const auto angles = std::get<glm::vec2>(value);
                data.inner_spot_angle = angles.x; data.outer_spot_angle = angles.y;
            }
            valid = valid_local_light(data);
        }
        if (!valid) return ComponentPropertyAccessResult::failed(
            ComponentPropertyAccessError::InvalidValue, "Invalid local light values or cone angles");
    }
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
    if (component_type == ComponentType::UIRect) {
        UIRectComponent probe;
        auto candidate = object->component<UIRectComponent>()->data();
        switch (property_id) {
        case ComponentPropertyId::UIRectEnabled: candidate.enabled = std::get<bool>(value); break;
        case ComponentPropertyId::UIRectAnchorMin: candidate.anchor_min = to_ui(std::get<glm::vec2>(value)); break;
        case ComponentPropertyId::UIRectAnchorMax: candidate.anchor_max = to_ui(std::get<glm::vec2>(value)); break;
        case ComponentPropertyId::UIRectPivot: candidate.pivot = to_ui(std::get<glm::vec2>(value)); break;
        case ComponentPropertyId::UIRectAnchoredPosition: candidate.anchored_position = to_ui(std::get<glm::vec2>(value)); break;
        case ComponentPropertyId::UIRectSizeDelta: candidate.size_delta = to_ui(std::get<glm::vec2>(value)); break;
        case ComponentPropertyId::UIRectMinimumSize: candidate.minimum_size = to_ui(std::get<glm::vec2>(value)); break;
        case ComponentPropertyId::UIRectRotation: candidate.rotation_degrees = std::get<float>(value); break;
        default: break;
        }
        if (!probe.set_data(candidate))
            return ComponentPropertyAccessResult::failed(
                ComponentPropertyAccessError::InvalidValue,
                "UI Rect anchors, pivot, size and position must be finite and valid");
    }
    if (component_type == ComponentType::UIImage) {
        UIImageComponent probe;
        auto candidate = object->component<UIImageComponent>()->data();
        switch (property_id) {
        case ComponentPropertyId::UIImageEnabled: candidate.enabled = std::get<bool>(value); break;
        case ComponentPropertyId::UIImageColor: {
            const auto c = std::get<glm::vec4>(value);
            candidate.color = {c.r, c.g, c.b, c.a};
            break;
        }
        case ComponentPropertyId::UIImageOpacity: candidate.opacity = std::get<float>(value); break;
        case ComponentPropertyId::UIImageRaycastTarget: candidate.raycast_target = std::get<bool>(value); break;
        case ComponentPropertyId::UIImageTextureReference:
            candidate.texture_ref.uuid = std::get<ComponentAssetUuid>(value).uuid; break;
        case ComponentPropertyId::UIImageMaintainAspect:
            candidate.maintain_aspect = std::get<bool>(value); break;
        default: break;
        }
        if (!probe.set_data(candidate))
            return ComponentPropertyAccessResult::failed(
                ComponentPropertyAccessError::InvalidValue, "Invalid UI Image color or opacity");
    }
    if (component_type == ComponentType::UIText) {
        UITextComponent probe;
        auto candidate = object->component<UITextComponent>()->data();
        switch (property_id) {
        case ComponentPropertyId::UITextEnabled: candidate.enabled = std::get<bool>(value); break;
        case ComponentPropertyId::UITextContent: candidate.utf8_text = std::get<std::string>(value); break;
        case ComponentPropertyId::UITextFontUuid: candidate.font_ref.uuid = std::get<std::string>(value); break;
        case ComponentPropertyId::UITextFontSize: candidate.font_size = std::get<float>(value); break;
        case ComponentPropertyId::UITextColor: {
            const auto c = std::get<glm::vec4>(value);
            candidate.color = {c.r, c.g, c.b, c.a}; break;
        }
        case ComponentPropertyId::UITextHorizontalAlign: {
            const auto e = std::get<ComponentPropertyEnumValue>(value);
            if (e.type != ComponentPropertyEnumType::UITextHorizontalAlign || e.value < 0 || e.value > 2)
                return ComponentPropertyAccessResult::failed(ComponentPropertyAccessError::InvalidValue,
                    "Invalid horizontal text alignment");
            candidate.horizontal_align = static_cast<sentwin::runtime::ui::UiTextHorizontalAlign>(e.value); break;
        }
        case ComponentPropertyId::UITextVerticalAlign: {
            const auto e = std::get<ComponentPropertyEnumValue>(value);
            if (e.type != ComponentPropertyEnumType::UITextVerticalAlign || e.value < 0 || e.value > 2)
                return ComponentPropertyAccessResult::failed(ComponentPropertyAccessError::InvalidValue,
                    "Invalid vertical text alignment");
            candidate.vertical_align = static_cast<sentwin::runtime::ui::UiTextVerticalAlign>(e.value); break;
        }
        case ComponentPropertyId::UITextWrap: candidate.wrap = std::get<bool>(value); break;
        case ComponentPropertyId::UITextClip: candidate.clip = std::get<bool>(value); break;
        default: break;
        }
        if (!probe.set_data(candidate))
            return ComponentPropertyAccessResult::failed(
                ComponentPropertyAccessError::InvalidValue, "Invalid UI Text data");
    }
    if (component_type == ComponentType::UICanvas) {
        UICanvasComponent probe;
        auto candidate = object->component<UICanvasComponent>()->data();
        switch (property_id) {
        case ComponentPropertyId::UICanvasEnabled: candidate.enabled = std::get<bool>(value); break;
        case ComponentPropertyId::UICanvasReferenceResolution: candidate.reference_resolution = to_ui(std::get<glm::vec2>(value)); break;
        case ComponentPropertyId::UICanvasScaleMode: {
            const auto choice = std::get<ComponentPropertyEnumValue>(value);
            if (choice.type != ComponentPropertyEnumType::UICanvasScaleMode ||
                (choice.value != 0 && choice.value != 1))
                return ComponentPropertyAccessResult::failed(
                    ComponentPropertyAccessError::InvalidValue, "Invalid UI Canvas scale mode");
            candidate.scale_mode = static_cast<sentwin::runtime::ui::UiCanvasScaleMode>(choice.value);
            break;
        }
        case ComponentPropertyId::UICanvasMatchWidthOrHeight: candidate.match_width_or_height = std::get<float>(value); break;
        case ComponentPropertyId::UICanvasSortOrder: candidate.sort_order = std::get<std::int32_t>(value); break;
        case ComponentPropertyId::UICanvasRenderMode: {
            const auto choice = std::get<ComponentPropertyEnumValue>(value);
            if (choice.type != ComponentPropertyEnumType::UICanvasRenderMode || choice.value < 0 || choice.value > 1)
                return ComponentPropertyAccessResult::failed(ComponentPropertyAccessError::InvalidValue, "Invalid Canvas render mode");
            candidate.render_mode = static_cast<sentwin::runtime::ui::UiCanvasRenderMode>(choice.value);
            break;
        }
        case ComponentPropertyId::UICanvasWorldSize: candidate.world_size = to_ui(std::get<glm::vec2>(value)); break;
        case ComponentPropertyId::UICanvasWorldPivot: candidate.world_pivot = to_ui(std::get<glm::vec2>(value)); break;
        case ComponentPropertyId::UICanvasWorldUnitsPerUiUnit: candidate.world_units_per_ui_unit = std::get<float>(value); break;
        case ComponentPropertyId::UICanvasWorldPointerMode: {
            const auto choice=std::get<ComponentPropertyEnumValue>(value);
            if(choice.type!=ComponentPropertyEnumType::UICanvasWorldPointerMode || choice.value<0 || choice.value>1)
                return ComponentPropertyAccessResult::failed(ComponentPropertyAccessError::InvalidValue,"Invalid World pointer mode");
            candidate.world_pointer_mode=static_cast<sentwin::runtime::ui::UiWorldPointerMode>(choice.value);break;
        }
        default: break;
        }
        if (!probe.set_data(candidate))
            return ComponentPropertyAccessResult::failed(
                ComponentPropertyAccessError::InvalidValue, "Invalid UI Canvas settings");
    }
    if (component_type == ComponentType::UIInputField) {
        auto data = object->component<UIInputFieldComponent>()->data();
        apply_input_field_property(data, property_id, value);
        UIInputFieldComponent probe;
        if (!probe.set_data(data)) return ComponentPropertyAccessResult::failed(
            ComponentPropertyAccessError::InvalidValue, "Invalid InputField configuration (password requires empty initial text)");
    }
    if (component_type == ComponentType::UIButton) {
        UIButtonComponent probe;
        auto candidate = object->component<UIButtonComponent>()->data();
        if (property_id == ComponentPropertyId::UIButtonEnabled)
            candidate.enabled = std::get<bool>(value);
        else if (property_id == ComponentPropertyId::UIButtonInteractable)
            candidate.interactable = std::get<bool>(value);
        else {
            const auto index = static_cast<std::size_t>(property_id) -
                static_cast<std::size_t>(ComponentPropertyId::UIButtonNormalColor);
            const auto c = std::get<glm::vec4>(value);
            candidate.state_colors[index] = {c.r, c.g, c.b, c.a};
        }
        if (!probe.set_data(candidate))
            return ComponentPropertyAccessResult::failed(
                ComponentPropertyAccessError::InvalidValue, "Invalid UI Button data");
    }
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
    const ComponentPropertyValue& value,
    float equality_tolerance) {
    auto validation = validate_property_value(
        scene, object_id, component_type, property_id, value);
    if (!validation.success) return validation;
    const ComponentPropertyDescriptor* property =
        find_property(component_type, property_id);
    auto before = read_property(
        scene, object_id, component_type, property_id);
    if (!before.success) return before;
    if (component_property_values_equal(*before.value, value, equality_tolerance))
        return ComponentPropertyAccessResult::ok(before.value, false);

    GameObject* object = scene.game_object(object_id);
    if(local_shadow_field(property_id)>=0) {
        bool changed=false;
        if(component_type==ComponentType::PointLight) {
            auto* light=object->component<PointLightComponent>();auto data=light->data();
            changed=set_local_shadow(data.shadow,property_id,value)&&light->set_data(data);
        } else {
            auto* light=object->component<SpotLightComponent>();auto data=light->data();
            changed=set_local_shadow(data.shadow,property_id,value)&&light->set_data(data);
        }
        if(!changed)return ComponentPropertyAccessResult::failed(ComponentPropertyAccessError::InvalidValue,"Invalid local shadow configuration");
        notify_component_changed(scene,object_id,*property);
        return ComponentPropertyAccessResult::ok(value,true);
    }
    switch (property_id) {
    case ComponentPropertyId::PointLightColor:
    case ComponentPropertyId::PointLightIntensity:
    case ComponentPropertyId::PointLightRange: {
        auto* light = object->component<PointLightComponent>();
        auto data = light->data();
        if (property_id == ComponentPropertyId::PointLightColor) data.color = std::get<glm::vec3>(value);
        if (property_id == ComponentPropertyId::PointLightIntensity) data.intensity = std::get<float>(value);
        if (property_id == ComponentPropertyId::PointLightRange) data.range = std::get<float>(value);
        if (!light->set_data(data)) return ComponentPropertyAccessResult::failed(
            ComponentPropertyAccessError::InvalidValue, "Invalid Point Light values");
        break;
    }
    case ComponentPropertyId::SpotLightColor:
    case ComponentPropertyId::SpotLightIntensity:
    case ComponentPropertyId::SpotLightRange:
    case ComponentPropertyId::SpotLightAngles: {
        auto* light = object->component<SpotLightComponent>();
        auto data = light->data();
        if (property_id == ComponentPropertyId::SpotLightColor) data.color = std::get<glm::vec3>(value);
        if (property_id == ComponentPropertyId::SpotLightIntensity) data.intensity = std::get<float>(value);
        if (property_id == ComponentPropertyId::SpotLightRange) data.range = std::get<float>(value);
        if (property_id == ComponentPropertyId::SpotLightAngles) {
            const auto angles = std::get<glm::vec2>(value);
            data.inner_spot_angle = angles.x; data.outer_spot_angle = angles.y;
        }
        if (!light->set_data(data)) return ComponentPropertyAccessResult::failed(
            ComponentPropertyAccessError::InvalidValue, "Invalid Spot Light values");
        break;
    }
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
    case ComponentPropertyId::UICanvasEnabled:
    case ComponentPropertyId::UICanvasReferenceResolution:
    case ComponentPropertyId::UICanvasScaleMode:
    case ComponentPropertyId::UICanvasMatchWidthOrHeight:
    case ComponentPropertyId::UICanvasSortOrder:
    case ComponentPropertyId::UICanvasRenderMode:
    case ComponentPropertyId::UICanvasWorldSize:
    case ComponentPropertyId::UICanvasWorldPivot:
    case ComponentPropertyId::UICanvasWorldUnitsPerUiUnit:
    case ComponentPropertyId::UICanvasWorldPointerMode: {
        auto* canvas = object->component<UICanvasComponent>();
        auto data = canvas->data();
        switch (property_id) {
        case ComponentPropertyId::UICanvasEnabled: data.enabled = std::get<bool>(value); break;
        case ComponentPropertyId::UICanvasReferenceResolution: data.reference_resolution = to_ui(std::get<glm::vec2>(value)); break;
        case ComponentPropertyId::UICanvasScaleMode: data.scale_mode = static_cast<sentwin::runtime::ui::UiCanvasScaleMode>(std::get<ComponentPropertyEnumValue>(value).value); break;
        case ComponentPropertyId::UICanvasMatchWidthOrHeight: data.match_width_or_height = std::get<float>(value); break;
        case ComponentPropertyId::UICanvasSortOrder: data.sort_order = std::get<std::int32_t>(value); break;
        case ComponentPropertyId::UICanvasRenderMode: data.render_mode = static_cast<sentwin::runtime::ui::UiCanvasRenderMode>(std::get<ComponentPropertyEnumValue>(value).value); break;
        case ComponentPropertyId::UICanvasWorldSize: data.world_size = to_ui(std::get<glm::vec2>(value)); break;
        case ComponentPropertyId::UICanvasWorldPivot: data.world_pivot = to_ui(std::get<glm::vec2>(value)); break;
        case ComponentPropertyId::UICanvasWorldUnitsPerUiUnit: data.world_units_per_ui_unit = std::get<float>(value); break;
        case ComponentPropertyId::UICanvasWorldPointerMode: data.world_pointer_mode=static_cast<sentwin::runtime::ui::UiWorldPointerMode>(std::get<ComponentPropertyEnumValue>(value).value);break;
        default: break;
        }
        if (!canvas->set_data(data))
            return ComponentPropertyAccessResult::failed(
                ComponentPropertyAccessError::InvalidValue, "Invalid UI Canvas settings");
        break;
    }
    case ComponentPropertyId::UIRectEnabled:
    case ComponentPropertyId::UIRectAnchorMin:
    case ComponentPropertyId::UIRectAnchorMax:
    case ComponentPropertyId::UIRectPivot:
    case ComponentPropertyId::UIRectAnchoredPosition:
    case ComponentPropertyId::UIRectSizeDelta:
    case ComponentPropertyId::UIRectMinimumSize:
    case ComponentPropertyId::UIRectRotation: {
        auto* rect = object->component<UIRectComponent>();
        auto data = rect->data();
        switch (property_id) {
        case ComponentPropertyId::UIRectEnabled: data.enabled = std::get<bool>(value); break;
        case ComponentPropertyId::UIRectAnchorMin: data.anchor_min = to_ui(std::get<glm::vec2>(value)); break;
        case ComponentPropertyId::UIRectAnchorMax: data.anchor_max = to_ui(std::get<glm::vec2>(value)); break;
        case ComponentPropertyId::UIRectPivot: data.pivot = to_ui(std::get<glm::vec2>(value)); break;
        case ComponentPropertyId::UIRectAnchoredPosition: data.anchored_position = to_ui(std::get<glm::vec2>(value)); break;
        case ComponentPropertyId::UIRectSizeDelta: data.size_delta = to_ui(std::get<glm::vec2>(value)); break;
        case ComponentPropertyId::UIRectMinimumSize: data.minimum_size = to_ui(std::get<glm::vec2>(value)); break;
        case ComponentPropertyId::UIRectRotation: data.rotation_degrees = std::get<float>(value); break;
        default: break;
        }
        if (!rect->set_data(data))
            return ComponentPropertyAccessResult::failed(
                ComponentPropertyAccessError::InvalidValue, "Invalid UI Rect data");
        break;
    }
    case ComponentPropertyId::UIImageEnabled:
    case ComponentPropertyId::UIImageColor:
    case ComponentPropertyId::UIImageOpacity:
    case ComponentPropertyId::UIImageRaycastTarget:
    case ComponentPropertyId::UIImageTextureReference:
    case ComponentPropertyId::UIImageMaintainAspect: {
        auto* image = object->component<UIImageComponent>();
        auto data = image->data();
        switch (property_id) {
        case ComponentPropertyId::UIImageEnabled: data.enabled = std::get<bool>(value); break;
        case ComponentPropertyId::UIImageColor: {
            const auto c = std::get<glm::vec4>(value);
            data.color = {c.r, c.g, c.b, c.a};
            break;
        }
        case ComponentPropertyId::UIImageOpacity: data.opacity = std::get<float>(value); break;
        case ComponentPropertyId::UIImageRaycastTarget: data.raycast_target = std::get<bool>(value); break;
        case ComponentPropertyId::UIImageTextureReference:
            data.texture_ref.uuid = std::get<ComponentAssetUuid>(value).uuid; break;
        case ComponentPropertyId::UIImageMaintainAspect:
            data.maintain_aspect = std::get<bool>(value); break;
        default: break;
        }
        if (!image->set_data(data))
            return ComponentPropertyAccessResult::failed(
                ComponentPropertyAccessError::InvalidValue, "Invalid UI Image data");
        break;
    }
    case ComponentPropertyId::UIInputFieldEnabled:
    case ComponentPropertyId::UIInputFieldInteractable:
    case ComponentPropertyId::UIInputFieldReadOnly:
    case ComponentPropertyId::UIInputFieldPassword:
    case ComponentPropertyId::UIInputFieldInitialText:
    case ComponentPropertyId::UIInputFieldPlaceholder:
    case ComponentPropertyId::UIInputFieldMaxGraphemes:
    case ComponentPropertyId::UIInputFieldFontSize:
    case ComponentPropertyId::UIInputFieldPadding:
    case ComponentPropertyId::UIInputFieldTextColor:
    case ComponentPropertyId::UIInputFieldBackgroundColor:
    case ComponentPropertyId::UIInputFieldAllowPasswordPaste:
    {
        auto* field = object->component<UIInputFieldComponent>();
        auto data = field->data();
        apply_input_field_property(data, property_id, value);
        if (!field->set_data(data)) return ComponentPropertyAccessResult::failed(
            ComponentPropertyAccessError::InvalidValue, "Invalid InputField configuration");
        break;
    }
    case ComponentPropertyId::UITextEnabled:
    case ComponentPropertyId::UITextContent:
    case ComponentPropertyId::UITextFontUuid:
    case ComponentPropertyId::UITextFontSize:
    case ComponentPropertyId::UITextColor:
    case ComponentPropertyId::UITextHorizontalAlign:
    case ComponentPropertyId::UITextVerticalAlign:
    case ComponentPropertyId::UITextWrap:
    case ComponentPropertyId::UITextClip: {
        auto* text = object->component<UITextComponent>();
        auto data = text->data();
        switch (property_id) {
        case ComponentPropertyId::UITextEnabled: data.enabled = std::get<bool>(value); break;
        case ComponentPropertyId::UITextContent: data.utf8_text = std::get<std::string>(value); break;
        case ComponentPropertyId::UITextFontUuid: data.font_ref.uuid = std::get<std::string>(value); break;
        case ComponentPropertyId::UITextFontSize: data.font_size = std::get<float>(value); break;
        case ComponentPropertyId::UITextColor: {
            const auto c = std::get<glm::vec4>(value);
            data.color = {c.r, c.g, c.b, c.a}; break;
        }
        case ComponentPropertyId::UITextHorizontalAlign: data.horizontal_align =
            static_cast<sentwin::runtime::ui::UiTextHorizontalAlign>(
                std::get<ComponentPropertyEnumValue>(value).value); break;
        case ComponentPropertyId::UITextVerticalAlign: data.vertical_align =
            static_cast<sentwin::runtime::ui::UiTextVerticalAlign>(
                std::get<ComponentPropertyEnumValue>(value).value); break;
        case ComponentPropertyId::UITextWrap: data.wrap = std::get<bool>(value); break;
        case ComponentPropertyId::UITextClip: data.clip = std::get<bool>(value); break;
        default: break;
        }
        if (!text->set_data(data))
            return ComponentPropertyAccessResult::failed(
                ComponentPropertyAccessError::InvalidValue, "Invalid UI Text data");
        break;
    }
    case ComponentPropertyId::UIButtonEnabled:
    case ComponentPropertyId::UIButtonInteractable:
    case ComponentPropertyId::UIButtonNormalColor:
    case ComponentPropertyId::UIButtonHoveredColor:
    case ComponentPropertyId::UIButtonPressedColor:
    case ComponentPropertyId::UIButtonDisabledColor: {
        auto* button = object->component<UIButtonComponent>();
        auto data = button->data();
        if (property_id == ComponentPropertyId::UIButtonEnabled)
            data.enabled = std::get<bool>(value);
        else if (property_id == ComponentPropertyId::UIButtonInteractable)
            data.interactable = std::get<bool>(value);
        else {
            const auto index = static_cast<std::size_t>(property_id) -
                static_cast<std::size_t>(ComponentPropertyId::UIButtonNormalColor);
            const auto c = std::get<glm::vec4>(value);
            data.state_colors[index] = {c.r, c.g, c.b, c.a};
        }
        if (!button->set_data(data))
            return ComponentPropertyAccessResult::failed(
                ComponentPropertyAccessError::InvalidValue, "Invalid UI Button data");
        break;
    }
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

} // namespace sentwin::scene
