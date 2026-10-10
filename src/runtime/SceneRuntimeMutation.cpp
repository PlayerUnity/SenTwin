#include "SceneRuntimeMutation.h"
#include "../scene/Scene.h"
#include "../scene/ComponentPropertyRegistry.h"

namespace nexus::runtime {
RuntimeBehaviorResult apply_scene_runtime_mutation(Scene& scene,
    const RuntimeMutationRequest& request, bool callbacks_allowed) {
    if (!scene.runtime_requests_allowed() || !request.play_session_generation.valid() ||
        !request.runtime_epoch.valid() || request.play_session_generation.value() != scene.play_session_generation() ||
        request.runtime_epoch.value() != scene.runtime_epoch())
        return RuntimeBehaviorResult::failed("Runtime mutation belongs to an expired Scene/session", RuntimeBehaviorStatus::AsyncResultExpired);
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
        const auto property = static_cast<nexus::scene::ComponentPropertyId>(
            request.property_id);
        const bool supported =
            (request.component_type == ComponentType::UIText &&
                property == nexus::scene::ComponentPropertyId::UITextContent) ||
            (request.component_type == ComponentType::UIImage &&
                property == nexus::scene::ComponentPropertyId::UIImageColor) ||
            (request.component_type == ComponentType::UIButton &&
                property == nexus::scene::ComponentPropertyId::UIButtonInteractable);
        const auto* value = std::get_if<nexus::scene::ComponentPropertyValue>(
            &request.value);
        if (!supported || !value || !callbacks_allowed)
            return RuntimeBehaviorResult::failed(
                "Unsupported Runtime UI property mutation",
                RuntimeBehaviorStatus::InvalidContext);
        const auto result = nexus::scene::write_property(
            scene, request.target_id, request.component_type, property, *value);
        return result.success ? RuntimeBehaviorResult::ok()
            : RuntimeBehaviorResult::failed(result.error);
    }
    return RuntimeBehaviorResult::failed(
        "Runtime SetValue does not support this Component yet",
        RuntimeBehaviorStatus::InvalidContext);
}

} // namespace nexus::runtime
