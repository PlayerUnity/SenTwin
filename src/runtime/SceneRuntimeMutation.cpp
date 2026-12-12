#include "SceneRuntimeMutation.h"
#include "../scene/Scene.h"
#include "../scene/ComponentPropertyRegistry.h"
#include "../scene/UIInputFieldComponent.h"
#include "../scene/PointLightComponent.h"
#include "../scene/SpotLightComponent.h"

namespace sentwin::runtime {
std::optional<RuntimeLocalLightState> read_scene_runtime_light(const Scene& scene, const RuntimeLocalLightIdentity& expected) {
    if (!scene.runtime_requests_allowed() || !scene.runtime_updates_enabled() || !expected.object.valid()) return {};
    RuntimeLocalLightState state;
    state.identity={expected.object,expected.type,scene.runtime_scene_scope(),scene.play_session_generation(),scene.runtime_epoch(),0};
    const auto* object=scene.game_object(expected.object);
    if (!object) return {};
    if (expected.type==ComponentType::PointLight) {
        const auto* light=object->component<scene::PointLightComponent>(); if(!light)return {};
        const auto& data=light->data(); state.data={data.color,data.intensity,data.range,20,30,data.shadow};
        state.identity.component=light->instance_identity();
    } else if (expected.type==ComponentType::SpotLight) {
        const auto* light=object->component<scene::SpotLightComponent>(); if(!light)return {};
        state.data=light->data(); state.identity.component=light->instance_identity();
    } else return {};
    if (expected.component && expected!=state.identity) return {};
    if (!expected.component && (expected.scene_scope || expected.play || expected.epoch)) return {};
    return state;
}
std::optional<ui::RuntimeTextRead> read_runtime_input_field(const Scene& scene,const ui::IRuntimeTextAccess& text,
    const GameObjectId& id,std::uint64_t expected) {
    if(!scene.runtime_requests_allowed())return {};
    const auto* object=scene.game_object(id);
    const auto* field=object?object->component<UIInputFieldComponent>():nullptr;
    if(!field || (expected && expected!=field->instance_identity()))return {};
    if(!expected)return ui::RuntimeTextRead{field->instance_identity(),{}}; // Binding never reads a password.
    const auto value=text.read_text(id,expected);
    return ui::RuntimeTextRead{expected,value.value_or(field->data().password?"":field->data().initial_text)};
}
RuntimeBehaviorResult apply_scene_runtime_mutation(Scene& scene,
    const RuntimeMutationRequest& request, bool callbacks_allowed,ui::IRuntimeTextAccess* text) {
    if (!scene.runtime_requests_allowed() || !request.play_session_generation.valid() ||
        !request.runtime_epoch.valid() || request.play_session_generation.value() != scene.play_session_generation() ||
        request.runtime_epoch.value() != scene.runtime_epoch())
        return RuntimeBehaviorResult::failed("Runtime mutation belongs to an expired Scene/session", RuntimeBehaviorStatus::AsyncResultExpired);
    if(request.kind==RuntimeMutationRequest::Kind::EditInputField) {
        auto* object=scene.game_object(request.target_id);
        auto* field=object?object->component<UIInputFieldComponent>():nullptr;
        if(!text||!callbacks_allowed||!field||field->instance_identity()!=request.component_identity)
            return RuntimeBehaviorResult::failed("Runtime InputField target is unavailable");
        text->ensure_field(request.target_id,request.component_identity,field->data());
        using Op=ui::RuntimeTextOperation;
        const auto operation=static_cast<Op>(request.property_id);
        if(operation==Op::SetText || operation==Op::SetTextSilent) {
            const auto* value=std::get_if<std::string>(&request.value);
            return value&&text->set_runtime_text(request.target_id,request.component_identity,*value,operation==Op::SetText)
                ?RuntimeBehaviorResult::ok():RuntimeBehaviorResult::failed("Runtime text rejected");
        }
        if(operation==Op::Focus) {text->request_focus(request.target_id,request.component_identity);return RuntimeBehaviorResult::ok();}
        if(operation==Op::Blur) {text->release_focus(request.target_id);return RuntimeBehaviorResult::ok();}
        const auto* value=std::get_if<bool>(&request.value);if(!value)return RuntimeBehaviorResult::failed("Invalid text operation");
        auto config=field->data();
        if(operation==Op::Interactable)config.interactable=*value;
        else if(operation==Op::ReadOnly)config.read_only=*value;
        else if(operation==Op::Password) {config.password=*value;config.initial_text.clear();}
        else return RuntimeBehaviorResult::failed("Unknown text operation");
        if(config==field->data())return RuntimeBehaviorResult::ok();
        if(!field->set_data(config))return RuntimeBehaviorResult::failed("Invalid runtime field configuration");
        // Publish the same Scene-only invalidation used by UI property writes.
        // Runtime text/configuration still never enters the Editor command history.
        scene.notify_component_changed(request.target_id,ComponentType::UIInputField,
            sentwin::scene::ComponentPropertyChangeImpact::SceneOnly);
        return RuntimeBehaviorResult::ok();
    }
    if (request.kind == RuntimeMutationRequest::Kind::RemoveGameObject) {
        return scene.destroy_runtime_game_object(request.target_id)
            ? RuntimeBehaviorResult::ok()
            : RuntimeBehaviorResult::failed("Runtime GameObject removal failed");
    }
    if (request.kind == RuntimeMutationRequest::Kind::CreateGameObject) {
        const auto* transform = std::get_if<Transform>(&request.value);
        return transform && scene.create_runtime_game_object(
                request.target_id, request.name, request.parent_id,
                *transform, request.active)
            ? RuntimeBehaviorResult::ok()
            : RuntimeBehaviorResult::failed("Runtime GameObject creation failed");
    }
    if (request.kind == RuntimeMutationRequest::Kind::RemoveBehavior) {
        return scene.remove_component(
                   request.target_id, ComponentType::Behavior).success()
            ? RuntimeBehaviorResult::ok()
            : RuntimeBehaviorResult::failed("Runtime Behavior removal failed");
    }
    if (request.kind == RuntimeMutationRequest::Kind::SetActive) {
        const auto* active = std::get_if<bool>(&request.value);
        return active && scene.set_runtime_game_object_active(
                request.target_id, *active)
            ? RuntimeBehaviorResult::ok()
            : RuntimeBehaviorResult::failed("Runtime Active mutation failed");
    }
    if (request.kind == RuntimeMutationRequest::Kind::SetOutline) {
        const auto* value = std::get_if<RuntimeOutlineValue>(&request.value);
        return callbacks_allowed && value && scene.set_runtime_outline(
                request.target_id, value->color, value->center, value->half_size)
            ? RuntimeBehaviorResult::ok() : RuntimeBehaviorResult::failed("Invalid Runtime outline target or color");
    }
    if (request.kind == RuntimeMutationRequest::Kind::SetBehaviorEnabled) {
        const auto* enabled = std::get_if<bool>(&request.value);
        return enabled && scene.set_runtime_behavior_enabled(
                request.target_id, *enabled)
            ? RuntimeBehaviorResult::ok()
            : RuntimeBehaviorResult::failed(
                "Runtime Behavior Enabled mutation failed");
    }
    if (request.kind == RuntimeMutationRequest::Kind::SetTransform ||
        request.component_type == ComponentType::Transform) {
        const auto* transform = std::get_if<Transform>(&request.value);
        if (!transform)
            return RuntimeBehaviorResult::failed(
                "Runtime Transform mutation has an invalid value",
                RuntimeBehaviorStatus::InvalidContext);
        return scene.set_runtime_game_object_transform(
                request.target_id, *transform)
            ? RuntimeBehaviorResult::ok()
            : RuntimeBehaviorResult::failed("Runtime Transform mutation failed");
    }
    if (request.kind == RuntimeMutationRequest::Kind::SetValue) {
        const auto property = static_cast<sentwin::scene::ComponentPropertyId>(
            request.property_id);
        const bool light = local_light_property(request.component_type,property);
        if (light && !read_scene_runtime_light(scene,{request.target_id,request.component_type,request.scene_scope,
                request.play_session_generation.value(),request.runtime_epoch.value(),request.component_identity}))
            return RuntimeBehaviorResult::failed("Local light component identity or Scene scope expired",RuntimeBehaviorStatus::AsyncResultExpired);
        if (light && (!request.component_identity || !request.scene_scope))
            return RuntimeBehaviorResult::failed("Local light mutation requires a bound component identity",RuntimeBehaviorStatus::InvalidContext);
        const bool supported = light ||
            (request.component_type == ComponentType::UIRect &&
                property == sentwin::scene::ComponentPropertyId::UIRectAnchoredPosition) ||
            (request.component_type == ComponentType::UIText &&
                property == sentwin::scene::ComponentPropertyId::UITextContent) ||
            (request.component_type == ComponentType::UIImage &&
                property == sentwin::scene::ComponentPropertyId::UIImageColor) ||
            (request.component_type == ComponentType::UIButton &&
                property == sentwin::scene::ComponentPropertyId::UIButtonInteractable);
        const auto* value = std::get_if<sentwin::scene::ComponentPropertyValue>(
            &request.value);
        if (!supported || !value || !callbacks_allowed)
            return RuntimeBehaviorResult::failed(
                "Unsupported Runtime component property mutation",
                RuntimeBehaviorStatus::InvalidContext);
        const auto result = sentwin::scene::write_property(
            scene, request.target_id, request.component_type, property, *value);
        return result.success ? RuntimeBehaviorResult::ok()
            : RuntimeBehaviorResult::failed(result.error);
    }
    return RuntimeBehaviorResult::failed(
        "Runtime SetValue does not support this Component yet",
        RuntimeBehaviorStatus::InvalidContext);
}

} // namespace sentwin::runtime
