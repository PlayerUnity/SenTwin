#include "InspectorPropertyEditCoordinator.h"
#include "../scene/UIInputFieldComponent.h"
#include "ComponentPropertyCommand.h"
#include "EditorTransaction.h"
#include "../scene/ComponentPropertyRegistry.h"
#include "../scene/Scene.h"
#include "../scene/ColliderComponent.h"
#include "../scene/UICanvasComponent.h"
#include "../scene/UIRectComponent.h"
#include "../scene/UIImageComponent.h"
#include "../scene/UITextComponent.h"
#include "../scene/UIButtonComponent.h"

namespace sentwin::editor {
namespace {
using namespace sentwin::scene;
bool property_session(const EditorEditSession& session) {
    return session.active() && session.descriptor().source == EditorEditSource::Inspector &&
        session.descriptor().property_id && session.descriptor().merge_key.starts_with("component-property:");
}
bool scope_matches(const EditorEditDescriptor& d, const EditorCommandContext& c) {
    return d.project_uuid == c.project_id && d.scene_id == c.scene_id && d.scene_generation == c.scene_generation;
}
std::string key(const InspectorPropertyEdit& op) {
    return "component-property:" + op.target.object.value() + ":" +
        std::to_string(static_cast<uint16_t>(op.target.component)) + ":" + std::to_string(static_cast<uint32_t>(op.property));
}
template<class T> bool read(const Scene& scene, const InspectorPropertyTarget& target, ComponentPropertyId id, T& out) {
    const auto value = read_property(scene, target.object, target.component, id);
    if (!value.success || !value.value) return false;
    const auto* typed = std::get_if<T>(&*value.value);
    if (!typed) return false;
    out = *typed; return true;
}
}
std::optional<CameraDrawerData> InspectorPropertyEditCoordinator::read_camera(
    const Scene& scene, const InspectorPropertyTarget& target, const EditorCommandScope& scope) {
    if (!scope.valid() || target.scope != scope || target.component != ComponentType::Camera) return {};
    CameraDrawerData data;
    if (!read(scene, target, ComponentPropertyId::CameraFieldOfViewDegrees, data.field_of_view_degrees) ||
        !read(scene, target, ComponentPropertyId::CameraNearPlane, data.near_plane) ||
        !read(scene, target, ComponentPropertyId::CameraFarPlane, data.far_plane)) return {};
    return data;
}
std::optional<DirectionalLightDrawerData> InspectorPropertyEditCoordinator::read_light(
    const Scene& scene, const InspectorPropertyTarget& target, const EditorCommandScope& scope) {
    if (!scope.valid() || target.scope != scope || target.component != ComponentType::DirectionalLight) return {};
    DirectionalLightDrawerData data;
    if (!read(scene, target, ComponentPropertyId::DirectionalLightColor, data.color) ||
        !read(scene, target, ComponentPropertyId::DirectionalLightIntensity, data.intensity) ||
        !read(scene, target, ComponentPropertyId::DirectionalLightCastShadows, data.cast_shadows) ||
        !read(scene, target, ComponentPropertyId::DirectionalLightShadowStrength, data.shadow_strength) ||
        !read(scene, target, ComponentPropertyId::DirectionalLightShadowBias, data.shadow_bias) ||
        !read(scene, target, ComponentPropertyId::DirectionalLightShadowNormalBias, data.shadow_normal_bias) ||
        !read(scene, target, ComponentPropertyId::DirectionalLightShadowDistance, data.shadow_distance) ||
        !read(scene, target, ComponentPropertyId::DirectionalLightShadowResolution, data.shadow_resolution)) return {};
    return data;
}
std::optional<PointLightData> InspectorPropertyEditCoordinator::read_point_light(
    const Scene& scene, const InspectorPropertyTarget& target, const EditorCommandScope& scope) {
    if (!scope.valid() || target.scope != scope || target.component != ComponentType::PointLight) return {};
    PointLightData data;
    if (!read(scene, target, ComponentPropertyId::PointLightColor, data.color) ||
        !read(scene, target, ComponentPropertyId::PointLightIntensity, data.intensity) ||
        !read(scene, target, ComponentPropertyId::PointLightRange, data.range) ||
        !read(scene,target,ComponentPropertyId::PointLightCastShadows,data.shadow.cast_shadows) ||
        !read(scene,target,ComponentPropertyId::PointLightShadowStrength,data.shadow.strength) ||
        !read(scene,target,ComponentPropertyId::PointLightShadowBias,data.shadow.depth_bias) ||
        !read(scene,target,ComponentPropertyId::PointLightShadowNormalBias,data.shadow.normal_bias) ||
        !read(scene,target,ComponentPropertyId::PointLightShadowResolution,data.shadow.resolution)) return {};
    return data;
}
std::optional<SpotLightData> InspectorPropertyEditCoordinator::read_spot_light(
    const Scene& scene, const InspectorPropertyTarget& target, const EditorCommandScope& scope) {
    if (!scope.valid() || target.scope != scope || target.component != ComponentType::SpotLight) return {};
    SpotLightData data; glm::vec2 angles;
    if (!read(scene, target, ComponentPropertyId::SpotLightColor, data.color) ||
        !read(scene, target, ComponentPropertyId::SpotLightIntensity, data.intensity) ||
        !read(scene, target, ComponentPropertyId::SpotLightRange, data.range) ||
        !read(scene, target, ComponentPropertyId::SpotLightAngles, angles) ||
        !read(scene,target,ComponentPropertyId::SpotLightCastShadows,data.shadow.cast_shadows) ||
        !read(scene,target,ComponentPropertyId::SpotLightShadowStrength,data.shadow.strength) ||
        !read(scene,target,ComponentPropertyId::SpotLightShadowBias,data.shadow.depth_bias) ||
        !read(scene,target,ComponentPropertyId::SpotLightShadowNormalBias,data.shadow.normal_bias) ||
        !read(scene,target,ComponentPropertyId::SpotLightShadowResolution,data.shadow.resolution)) return {};
    data.inner_spot_angle = angles.x; data.outer_spot_angle = angles.y;
    return data;
}
std::optional<ColliderDrawerData> InspectorPropertyEditCoordinator::read_collider(
    const Scene& scene,const InspectorPropertyTarget& target,const EditorCommandScope& scope) {
    const bool box=target.component==ComponentType::BoxCollider;
    if(!scope.valid()||target.scope!=scope||(!box&&target.component!=ComponentType::SphereCollider))return {};
    ColliderDrawerData data;data.minimum_extent=ColliderComponent::kMinimumExtent;
    if(!read(scene,target,box?ComponentPropertyId::BoxColliderEnabled:ComponentPropertyId::SphereColliderEnabled,data.enabled)||
        !read(scene,target,box?ComponentPropertyId::BoxColliderCenter:ComponentPropertyId::SphereColliderCenter,data.center)||
        !read(scene,target,box?ComponentPropertyId::BoxColliderIsTrigger:ComponentPropertyId::SphereColliderIsTrigger,data.is_trigger)||
        !read(scene,target,box?ComponentPropertyId::BoxColliderContactEnabled:ComponentPropertyId::SphereColliderContactEnabled,data.contact_enabled)||
        !read(scene,target,box?ComponentPropertyId::BoxColliderFriction:ComponentPropertyId::SphereColliderFriction,data.friction)||
        !read(scene,target,box?ComponentPropertyId::BoxColliderRestitution:ComponentPropertyId::SphereColliderRestitution,data.restitution))return {};
    if(box?!read(scene,target,ComponentPropertyId::BoxColliderSize,data.size):
        !read(scene,target,ComponentPropertyId::SphereColliderRadius,data.radius))return {};
    return data;
}
std::optional<RigidbodyDrawerData> InspectorPropertyEditCoordinator::read_rigidbody(
    const Scene& scene,const InspectorPropertyTarget& target,const EditorCommandScope& scope) {
    if(!scope.valid()||target.scope!=scope||target.component!=ComponentType::Rigidbody)return {};
    RigidbodyDrawerData data;
    if(!read(scene,target,ComponentPropertyId::RigidbodyEnabled,data.enabled)||
        !read(scene,target,ComponentPropertyId::RigidbodyMotionType,data.motion)||
        !read(scene,target,ComponentPropertyId::RigidbodyMass,data.mass)||
        !read(scene,target,ComponentPropertyId::RigidbodyUseGravity,data.use_gravity)||
        !read(scene,target,ComponentPropertyId::RigidbodyLinearDamping,data.linear_damping)||
        !read(scene,target,ComponentPropertyId::RigidbodyAngularDamping,data.angular_damping)||
        !read(scene,target,ComponentPropertyId::RigidbodyInitialLinearVelocity,data.initial_linear_velocity)||
        !read(scene,target,ComponentPropertyId::RigidbodyInitialAngularVelocity,data.initial_angular_velocity)||
        !read(scene,target,ComponentPropertyId::RigidbodyFreezeRotation,data.freeze_rotation)||
        !read(scene,target,ComponentPropertyId::RigidbodyAllowSleep,data.allow_sleep)||
        !read(scene,target,ComponentPropertyId::RigidbodyIsSleeping,data.is_sleeping)||
        !read(scene,target,ComponentPropertyId::RigidbodyInterpolation,data.interpolation)||
        !read(scene,target,ComponentPropertyId::RigidbodyCollisionDetection,data.collision)||
        !read(scene,target,ComponentPropertyId::RigidbodyMaxLinearVelocity,data.max_linear_velocity)||
        !read(scene,target,ComponentPropertyId::RigidbodyMaxAngularVelocity,data.max_angular_velocity))return {};
    const auto* object=scene.game_object(target.object);
    data.has_collider=object&&(object->has_component(ComponentType::BoxCollider)||object->has_component(ComponentType::SphereCollider));
    return data;
}
std::optional<sentwin::runtime::ui::UiComponentValue> InspectorPropertyEditCoordinator::read_ui(
    const Scene& scene,const InspectorPropertyTarget& target,const EditorCommandScope& scope){
    if(!scope.valid()||target.scope!=scope)return {};
    const auto* object=scene.game_object(target.object);if(!object)return {};
    switch(target.component){
    case ComponentType::UICanvas:if(const auto* c=object->component<UICanvasComponent>())return c->data();break;
    case ComponentType::UIRect:if(const auto* c=object->component<UIRectComponent>())return c->data();break;
    case ComponentType::UIImage:if(const auto* c=object->component<UIImageComponent>())return c->data();break;
    case ComponentType::UIText:if(const auto* c=object->component<UITextComponent>())return c->data();break;
    case ComponentType::UIButton:if(const auto* c=object->component<UIButtonComponent>())return c->data();break;
    case ComponentType::UIInputField:if(const auto* c=object->component<UIInputFieldComponent>())return c->data();break;
    default:break;
    }return {};
}
InspectorPropertyEditResult InspectorPropertyEditCoordinator::finish_before_begin(
    EditorCommandStack& stack, EditorEditSession& session, EditorCommandContext& context) {
    InspectorPropertyEditResult result;
    if (!session.active()) return result;
    result.cancelled_ui_drag = session.descriptor().merge_key.starts_with("ui-rect-drag:");
    result.command = result.cancelled_ui_drag || !session.changed() ||
        session.descriptor().source == EditorEditSource::InspectorSelection
        ? session.cancel_edit(context) : session.commit_edit(stack, context);
    if (!result.command.success && session.active()) session.cancel_edit(context);
    return result;
}
InspectorPropertyEditResult InspectorPropertyEditCoordinator::apply(Scene& scene, EditorCommandStack& stack,
    EditorEditSession& session, EditorCommandContext& context, const InspectorPropertyEdit& op, bool editable) {
    InspectorPropertyEditResult result;
    if (!op.event.activated && !op.event.deactivated && !op.event.enter && !op.event.escape && !op.event.changed)
        return result;
    if (!editable || !op.target.scope.valid() || op.target.scope != context.command_scope() ||
        stack.current_command_scope() != context.command_scope() || !stack.accepting_commands()) {
        result.command = EditorCommandResult::failed("Expired or read-only Inspector property target", EditorCommandError::SceneMismatch);
        return result;
    }
    const auto owns = [&] {
        if (!property_session(session)) return false;
        const auto& d = session.descriptor();
        return scope_matches(d, context) && d.game_object_id == op.target.object &&
            d.component_type == op.target.component && d.property_id == op.property;
    };
    if (op.event.activated || (op.event.discrete && op.event.changed && !owns())) {
        result = finish_before_begin(stack, session, context);
        if (!result.command.success) return result;
        const auto before = read_property(scene, op.target.object, op.target.component, op.property);
        if (!before.success || !before.value) {
            result.command = EditorCommandResult::failed(before.error, EditorCommandError::InvalidProperty); return result;
        }
        result.command = session.begin_edit({.project_uuid = context.project_id, .scene_id = context.scene_id,
            .scene_generation = context.scene_generation, .game_object_id = op.target.object,
            .component_type = op.target.component, .property_id = op.property, .merge_key = key(op),
            .source = EditorEditSource::Inspector, .before_value = *before.value},
            std::make_unique<ComponentPropertyCommand>(context.project_id, context.scene_id, context.scene_generation,
                op.target.object, op.target.component, op.property, *before.value, *before.value, key(op)), context);
        if (!result.command.success) return result;
    }
    if (!owns()) return result;
    if (op.event.escape) { result.command = session.cancel_edit(context); return result; }
    const auto* before = std::any_cast<ComponentPropertyValue>(&session.descriptor().before_value);
    if (!before) {
        session.cancel_edit(context);
        result.command = EditorCommandResult::failed("Inspector property before value is unavailable", EditorCommandError::InvalidProperty); return result;
    }
    if (op.event.changed) {
        result.command = session.preview_update(op.candidate,
            std::make_unique<ComponentPropertyCommand>(context.project_id, context.scene_id, context.scene_generation,
                op.target.object, op.target.component, op.property, *before, op.candidate, key(op)), context);
        if (!result.command.success) { session.cancel_edit(context); return result; }
    }
    if (op.event.deactivated || op.event.enter || (op.event.discrete && op.event.changed)) {
        const auto current = read_property(scene, op.target.object, op.target.component, op.property);
        const bool changed = session.changed() && current.success && current.value &&
            !component_property_values_equal(*before, *current.value);
        result.command = changed ? session.commit_edit(stack, context) : session.cancel_edit(context);
    }
    return result;
}
EditorCommandResult InspectorPropertyEditCoordinator::reconcile(const Scene* scene, EditorCommandStack& stack,
    EditorEditSession& session, EditorCommandContext& context, const GameObjectId& selected,
    bool editable, bool escape, bool focus_lost) {
    if (!property_session(session)) return EditorCommandResult::no_change();
    const auto& d = session.descriptor();
    if (!scope_matches(d, context) || !scene || !editable || escape ||
        !read_property(*scene, d.game_object_id, d.component_type, *d.property_id).success)
        return session.cancel_edit(context);
    if (focus_lost || selected != d.game_object_id)
        return session.changed() ? session.commit_edit(stack, context) : session.cancel_edit(context);
    return EditorCommandResult::no_change();
}
}
