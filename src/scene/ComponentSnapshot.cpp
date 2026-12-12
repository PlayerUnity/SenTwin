#include "ComponentSnapshot.h"

#include "CameraComponent.h"
#include "BehaviorComponent.h"
#include "ScriptComponent.h"
#include "DirectionalLightComponent.h"
#include "MeshRendererComponent.h"
#include "ModelComponent.h"
#include "TransformComponent.h"
#include "ColliderComponent.h"
#include "RigidbodyComponent.h"

#include <cmath>
#include <type_traits>
#include <unordered_set>

namespace sentwin::scene {

bool script_snapshot_equal(
    const ScriptSnapshot& left,
    const ScriptSnapshot& right) noexcept {
    if (left.script_asset_uuid != right.script_asset_uuid ||
        left.script_type_id != right.script_type_id ||
        left.enabled != right.enabled || left.version != right.version ||
        left.serialized_properties.size() !=
            right.serialized_properties.size())
        return false;
    for (std::size_t i = 0; i < left.serialized_properties.size(); ++i) {
        const auto& a = left.serialized_properties[i];
        const auto& b = right.serialized_properties[i];
        if (a.property_id != b.property_id ||
            !behavior_property_value_equal(a.value, b.value))
            return false;
    }
    return true;
}
namespace {

template <typename T>
bool finite_vector(const T& value) {
    for (int index = 0; index < value.length(); ++index)
        if (!std::isfinite(value[index])) return false;
    return true;
}

std::uint32_t snapshot_version(const ComponentSnapshot& snapshot) {
    return std::visit([](const auto& value) { return value.version; }, snapshot);
}

} // namespace

ComponentType component_type(const ComponentSnapshot& snapshot) noexcept {
    return std::visit([](const auto& value) {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, TransformSnapshot>)
            return ComponentType::Transform;
        else if constexpr (std::is_same_v<T, MeshRendererSnapshot>)
            return ComponentType::MeshRenderer;
        else if constexpr (std::is_same_v<T, ModelSnapshot>)
            return ComponentType::Model;
        else if constexpr (std::is_same_v<T, CameraSnapshot>)
            return ComponentType::Camera;
        else if constexpr (std::is_same_v<T, DirectionalLightSnapshot>)
            return ComponentType::DirectionalLight;
        else if constexpr (std::is_same_v<T, PointLightSnapshot>)
            return ComponentType::PointLight;
        else if constexpr (std::is_same_v<T, SpotLightSnapshot>)
            return ComponentType::SpotLight;
        else if constexpr (std::is_same_v<T, BehaviorSnapshot>)
            return ComponentType::Behavior;
        else if constexpr (std::is_same_v<T, ScriptSnapshot>)
            return ComponentType::Script;
        else if constexpr (std::is_same_v<T, BoxColliderSnapshot>)
            return ComponentType::BoxCollider;
        else if constexpr (std::is_same_v<T, SphereColliderSnapshot>)
            return ComponentType::SphereCollider;
        else if constexpr (std::is_same_v<T, UICanvasSnapshot>)
            return ComponentType::UICanvas;
        else if constexpr (std::is_same_v<T, UIRectSnapshot>)
            return ComponentType::UIRect;
        else if constexpr (std::is_same_v<T, UIImageSnapshot>)
            return ComponentType::UIImage;
        else if constexpr (std::is_same_v<T, UITextSnapshot>)
            return ComponentType::UIText;
        else if constexpr (std::is_same_v<T, UIInputFieldSnapshot>)
            return ComponentType::UIInputField;
        else if constexpr (std::is_same_v<T, UIButtonSnapshot>)
            return ComponentType::UIButton;
        else
            return ComponentType::Rigidbody;
    }, snapshot);
}

std::optional<ComponentSnapshot> capture_component_snapshot(
    const Component& component,
    std::string* error) {
    switch (component.type()) {
    case ComponentType::Transform:
        if (const auto* value = dynamic_cast<const TransformComponent*>(&component))
            return TransformSnapshot{value->local_transform()};
        break;
    case ComponentType::MeshRenderer:
        if (const auto* value = dynamic_cast<const MeshRendererComponent*>(&component))
            return MeshRendererSnapshot{
                value->mesh().handle, value->material_ref().handle,
                value->material(), kComponentSnapshotVersion, value->embedded_model()};
        break;
    case ComponentType::Model:
        if (const auto* value = dynamic_cast<const ModelComponent*>(&component))
            return ModelSnapshot{value->model_ref(),kComponentSnapshotVersion,value->material_overrides()};
        break;
    case ComponentType::Camera:
        if (const auto* value = dynamic_cast<const CameraComponent*>(&component))
            return CameraSnapshot{
                value->field_of_view_degrees(), value->near_plane(),
                value->far_plane()};
        break;
    case ComponentType::DirectionalLight:
        if (const auto* value =
                dynamic_cast<const DirectionalLightComponent*>(&component))
            return DirectionalLightSnapshot{
                value->color(), value->intensity(), value->cast_shadows(),
                value->shadow_strength(), value->shadow_bias(),
                value->shadow_normal_bias(), value->shadow_distance(),
                value->shadow_resolution()};
        break;
    case ComponentType::PointLight:
        if (const auto* value = dynamic_cast<const PointLightComponent*>(&component))
            return PointLightSnapshot{value->data()};
        break;
    case ComponentType::SpotLight:
        if (const auto* value = dynamic_cast<const SpotLightComponent*>(&component))
            return SpotLightSnapshot{value->data()};
        break;
    case ComponentType::Behavior:
        if (const auto* value = dynamic_cast<const BehaviorComponent*>(&component))
            return BehaviorSnapshot{
                value->behavior_type_id(), value->enabled(),
                value->serialized_properties(), value->execution_order()};
        break;
    case ComponentType::Script:
        if (const auto* value = dynamic_cast<const ScriptComponent*>(&component))
            return ScriptSnapshot{value->script_asset_uuid(),
                value->script_type_id(), value->enabled(),
                value->serialized_properties()};
        break;
    case ComponentType::BoxCollider:
        if (const auto* value = dynamic_cast<const BoxColliderComponent*>(&component))
            return BoxColliderSnapshot{{value->enabled(), value->center(),
                value->is_trigger(), value->layer(), value->contact_enabled(),
                value->friction(), value->restitution()},
                value->size()};
        break;
    case ComponentType::SphereCollider:
        if (const auto* value = dynamic_cast<const SphereColliderComponent*>(&component))
            return SphereColliderSnapshot{{value->enabled(), value->center(),
                value->is_trigger(), value->layer(), value->contact_enabled(),
                value->friction(), value->restitution()},
                value->radius()};
        break;
    case ComponentType::Rigidbody:
        if (const auto* value = dynamic_cast<const RigidbodyComponent*>(&component))
            return RigidbodySnapshot{value->motion_type(), value->mass(),
                value->use_gravity(), value->linear_damping(), value->angular_damping(),
                value->initial_linear_velocity(), value->initial_angular_velocity(),
                value->freeze_rotation(), value->enabled(), kComponentSnapshotVersion,
                value->allow_sleep(), value->interpolation(), value->collision_detection(),
                value->max_linear_velocity(), value->max_angular_velocity()};
        break;
    case ComponentType::UICanvas:
        if (const auto* value = dynamic_cast<const UICanvasComponent*>(&component))
            return UICanvasSnapshot{value->data()};
        break;
    case ComponentType::UIRect:
        if (const auto* value = dynamic_cast<const UIRectComponent*>(&component))
            return UIRectSnapshot{value->data()};
        break;
    case ComponentType::UIImage:
        if (const auto* value = dynamic_cast<const UIImageComponent*>(&component))
            return UIImageSnapshot{value->data()};
        break;
    case ComponentType::UIText:
        if (const auto* value = dynamic_cast<const UITextComponent*>(&component))
            return UITextSnapshot{value->data()};
        break;
    case ComponentType::UIInputField:
        if (const auto* value = dynamic_cast<const UIInputFieldComponent*>(&component))
            return UIInputFieldSnapshot{value->data()};
        break;
    case ComponentType::UIButton:
        if (const auto* value = dynamic_cast<const UIButtonComponent*>(&component))
            return UIButtonSnapshot{value->data()};
        break;
    default:
        break;
    }
    if (error) *error = "Component type is unsupported or does not match its runtime type";
    return std::nullopt;
}

ComponentSnapshotResult validate_component_snapshot(
    const ComponentSnapshot& snapshot) {
    if (snapshot_version(snapshot) != kComponentSnapshotVersion)
        return ComponentSnapshotResult::failed(
            "Component snapshot version is unsupported");
    return std::visit([](const auto& value) -> ComponentSnapshotResult {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, TransformSnapshot>) {
            if (!finite_vector(value.local.position) ||
                !finite_vector(value.local.rotation) ||
                !finite_vector(value.local.scale))
                return ComponentSnapshotResult::failed(
                    "Transform snapshot contains a non-finite value");
        } else if constexpr (std::is_same_v<T, ModelSnapshot>) {
            if(value.material_overrides.size()>65536)return ComponentSnapshotResult::failed("Too many Model material overrides");
            for(const auto& [slot,uuid]:value.material_overrides)
                if(!slot.starts_with("model-slot-v1 ")||slot.size()>65536||uuid.empty()||uuid.size()>1024)
                    return ComponentSnapshotResult::failed("Invalid Model material override");
        } else if constexpr (std::is_same_v<T, CameraSnapshot>) {
            if (!std::isfinite(value.field_of_view_degrees) ||
                !std::isfinite(value.near_plane) ||
                !std::isfinite(value.far_plane) ||
                value.field_of_view_degrees < 1.0f ||
                value.field_of_view_degrees > 179.0f ||
                value.near_plane < 0.001f ||
                value.far_plane < value.near_plane + 0.001f)
                return ComponentSnapshotResult::failed(
                    "Camera snapshot contains invalid projection values");
        } else if constexpr (std::is_same_v<T, DirectionalLightSnapshot>) {
            if (!finite_vector(value.color) || !std::isfinite(value.intensity) ||
                value.color.x < 0.0f || value.color.y < 0.0f ||
                value.color.z < 0.0f || value.intensity < 0.0f ||
                !std::isfinite(value.shadow_strength) ||
                value.shadow_strength < 0.0f || value.shadow_strength > 1.0f ||
                !std::isfinite(value.shadow_bias) || value.shadow_bias < 0.0f ||
                value.shadow_bias > 0.1f ||
                !std::isfinite(value.shadow_normal_bias) ||
                value.shadow_normal_bias < 0.0f || value.shadow_normal_bias > 1.0f ||
                !std::isfinite(value.shadow_distance) ||
                value.shadow_distance < 0.1f || value.shadow_distance > 100000.0f ||
                !DirectionalLightComponent::valid_shadow_resolution(
                    value.shadow_resolution))
                return ComponentSnapshotResult::failed(
                    "Directional light snapshot contains invalid values");
        } else if constexpr (std::is_same_v<T, PointLightSnapshot> || std::is_same_v<T, SpotLightSnapshot>) {
            if (!valid_local_light(value.data))
                return ComponentSnapshotResult::failed("Local light snapshot contains invalid values");
        } else if constexpr (std::is_same_v<T, MeshRendererSnapshot>) {
            if (value.embedded_model && (!value.embedded_model->valid() ||
                    value.mesh_ref.valid() || value.material_ref.valid()))
                return ComponentSnapshotResult::failed("Invalid embedded Model Mesh renderer");
            if (!finite_vector(value.material.base_color) ||
                !std::isfinite(value.material.roughness) ||
                !std::isfinite(value.material.metallic))
                return ComponentSnapshotResult::failed(
                    "Mesh renderer snapshot contains invalid material values");
        } else if constexpr (std::is_same_v<T, BoxColliderSnapshot> ||
                             std::is_same_v<T, SphereColliderSnapshot>) {
            if (!ColliderComponent::finite(value.common.center) ||
                value.common.layer > ColliderComponent::kMaximumLayer ||
                !std::isfinite(value.common.friction) ||
                value.common.friction < 0.0f || value.common.friction > 1.0f ||
                !std::isfinite(value.common.restitution) ||
                value.common.restitution < 0.0f || value.common.restitution > 1.0f)
                return ComponentSnapshotResult::failed(
                    "Collider snapshot contains invalid common values");
            if constexpr (std::is_same_v<T, BoxColliderSnapshot>) {
                if (!ColliderComponent::valid_size(value.size))
                    return ComponentSnapshotResult::failed(
                        "Box Collider size must be finite and positive");
            } else if (!ColliderComponent::valid_radius(value.radius)) {
                return ComponentSnapshotResult::failed(
                    "Sphere Collider radius must be finite and positive");
            }
        } else if constexpr (std::is_same_v<T, UICanvasSnapshot>) {
            UICanvasComponent probe;
            if ((value.data_version != UICanvasComponent::kDataVersion && value.data_version != 1) ||
                (value.data_version == 1 && value.data.render_mode != sentwin::runtime::ui::UiCanvasRenderMode::ScreenSpaceOverlay) ||
                !probe.set_data(value.data))
                return ComponentSnapshotResult::failed("UI Canvas snapshot contains invalid values or version");
        } else if constexpr (std::is_same_v<T, UIRectSnapshot>) {
            UIRectComponent probe;
            if (value.data_version != UIRectComponent::kDataVersion ||
                !probe.set_data(value.data))
                return ComponentSnapshotResult::failed("UI Rect snapshot contains invalid values or version");
        } else if constexpr (std::is_same_v<T, UIImageSnapshot>) {
            UIImageComponent probe;
            if (value.data_version != UIImageComponent::kDataVersion ||
                !probe.set_data(value.data))
                return ComponentSnapshotResult::failed("UI Image snapshot contains invalid values or version");
        } else if constexpr (std::is_same_v<T, UITextSnapshot>) {
            UITextComponent probe;
            if (value.data_version != UITextComponent::kDataVersion ||
                !probe.set_data(value.data))
                return ComponentSnapshotResult::failed("UI Text snapshot contains invalid values or version");
        } else if constexpr (std::is_same_v<T, UIInputFieldSnapshot>) {
            UIInputFieldComponent probe;
            if (value.data_version != UIInputFieldComponent::kDataVersion || !probe.set_data(value.data))
                return ComponentSnapshotResult::failed("Invalid UI InputField configuration/version");
        } else if constexpr (std::is_same_v<T, UIButtonSnapshot>) {
            UIButtonComponent probe;
            if (value.data_version != UIButtonComponent::kDataVersion ||
                !probe.set_data(value.data))
                return ComponentSnapshotResult::failed("UI Button snapshot contains invalid values or version");
        } else if constexpr (std::is_same_v<T, RigidbodySnapshot>) {
            if ((value.motion_type != RigidbodyMotionType::Dynamic &&
                 value.motion_type != RigidbodyMotionType::Kinematic) ||
                !RigidbodyComponent::valid_mass(value.mass) ||
                !RigidbodyComponent::valid_damping(value.linear_damping) ||
                !RigidbodyComponent::valid_damping(value.angular_damping) ||
                !RigidbodyComponent::finite(value.initial_linear_velocity) ||
                !RigidbodyComponent::finite(value.initial_angular_velocity) ||
                (value.interpolation != RigidbodyInterpolation::None &&
                 value.interpolation != RigidbodyInterpolation::Interpolate) ||
                (value.collision_detection != RigidbodyCollisionDetection::Discrete &&
                 value.collision_detection != RigidbodyCollisionDetection::Continuous) ||
                !RigidbodyComponent::valid_max_velocity(value.max_linear_velocity) ||
                !RigidbodyComponent::valid_max_velocity(value.max_angular_velocity))
                return ComponentSnapshotResult::failed("Rigidbody snapshot contains invalid values");
        } else if constexpr (std::is_same_v<T, BehaviorSnapshot> ||
                             std::is_same_v<T, ScriptSnapshot>) {
            std::unordered_set<std::string> ids;
            for (const SerializedBehaviorProperty& property :
                 value.serialized_properties) {
                if (property.property_id.empty() ||
                    !ids.insert(property.property_id).second)
                    return ComponentSnapshotResult::failed(
                        "Behavior snapshot contains an empty or duplicate PropertyId");
                const bool finite = std::visit([](const auto& item) {
                    using V = std::decay_t<decltype(item)>;
                    if constexpr (std::is_same_v<V, float>)
                        return std::isfinite(item);
                    else if constexpr (std::is_same_v<V, glm::vec2> ||
                                       std::is_same_v<V, glm::vec3> ||
                                       std::is_same_v<V, glm::vec4>)
                        return finite_vector(item);
                    return true;
                }, property.value);
                if (!finite)
                    return ComponentSnapshotResult::failed(
                        "Behavior snapshot contains a non-finite property value");
            }
        }
        return ComponentSnapshotResult::ok();
    }, snapshot);
}

ComponentSnapshotResult restore_component_snapshot(
    Component& component,
    const ComponentSnapshot& snapshot) {
    if (auto validation = validate_component_snapshot(snapshot);
        !validation.success)
        return validation;
    return std::visit([&](const auto& value) -> ComponentSnapshotResult {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, TransformSnapshot>) {
            auto* target = dynamic_cast<TransformComponent*>(&component);
            if (!target) return ComponentSnapshotResult::failed(
                "Component type does not match Transform snapshot");
            target->local_transform() = value.local;
        } else if constexpr (std::is_same_v<T, PointLightSnapshot> || std::is_same_v<T, SpotLightSnapshot>) {
            using Light = std::conditional_t<std::is_same_v<T, PointLightSnapshot>, PointLightComponent, SpotLightComponent>;
            auto* target = dynamic_cast<Light*>(&component);
            if (!target || !target->set_data(value.data))
                return ComponentSnapshotResult::failed("Component does not match local light snapshot");
        } else if constexpr (std::is_same_v<T, MeshRendererSnapshot>) {
            auto* target = dynamic_cast<MeshRendererComponent*>(&component);
            if (!target) return ComponentSnapshotResult::failed(
                "Component type does not match MeshRenderer snapshot");
            MeshRef mesh;
            mesh.handle = value.mesh_ref;
            MaterialRef material;
            material.handle = value.material_ref;
            target->mesh() = std::move(mesh);
            target->material_ref() = std::move(material);
            target->material() = value.material;
            target->set_embedded_model(value.embedded_model);
        } else if constexpr (std::is_same_v<T, ModelSnapshot>) {
            auto* target = dynamic_cast<ModelComponent*>(&component);
            if (!target) return ComponentSnapshotResult::failed(
                "Component type does not match Model snapshot");
            target->set_model_ref(value.model_ref);
            target->set_material_overrides(value.material_overrides);
            target->set_runtime_instance(nullptr);
        } else if constexpr (std::is_same_v<T, CameraSnapshot>) {
            auto* target = dynamic_cast<CameraComponent*>(&component);
            if (!target) return ComponentSnapshotResult::failed(
                "Component type does not match Camera snapshot");
            target->set_field_of_view_degrees(value.field_of_view_degrees);
            target->set_near_plane(value.near_plane);
            target->set_far_plane(value.far_plane);
        } else if constexpr (std::is_same_v<T, DirectionalLightSnapshot>) {
            auto* target = dynamic_cast<DirectionalLightComponent*>(&component);
            if (!target) return ComponentSnapshotResult::failed(
                "Component type does not match DirectionalLight snapshot");
            target->set_color(value.color);
            target->set_intensity(value.intensity);
            target->set_cast_shadows(value.cast_shadows);
            target->set_shadow_strength(value.shadow_strength);
            target->set_shadow_bias(value.shadow_bias);
            target->set_shadow_normal_bias(value.shadow_normal_bias);
            target->set_shadow_distance(value.shadow_distance);
            target->set_shadow_resolution(value.shadow_resolution);
        } else if constexpr (std::is_same_v<T, BehaviorSnapshot>) {
            auto* target = dynamic_cast<BehaviorComponent*>(&component);
            if (!target) return ComponentSnapshotResult::failed(
                "Component type does not match Behavior snapshot");
            target->set_behavior_type_id(value.behavior_type_id);
            target->set_enabled(value.enabled);
            target->serialized_properties() = value.serialized_properties;
            target->set_execution_order(value.execution_order);
            target->reset_runtime_state();
        } else if constexpr (std::is_same_v<T, ScriptSnapshot>) {
            auto* target = dynamic_cast<ScriptComponent*>(&component);
            if (!target) return ComponentSnapshotResult::failed(
                "Component type does not match Script snapshot");
            target->set_identity(value.script_asset_uuid, value.script_type_id);
            target->set_enabled(value.enabled);
            target->serialized_properties() = value.serialized_properties;
            target->set_runtime_state(ScriptRuntimeState::Unloaded);
        } else if constexpr (std::is_same_v<T, BoxColliderSnapshot> ||
                             std::is_same_v<T, SphereColliderSnapshot>) {
            using Target = std::conditional_t<std::is_same_v<T, BoxColliderSnapshot>,
                BoxColliderComponent, SphereColliderComponent>;
            auto* target = dynamic_cast<Target*>(&component);
            if (!target) return ComponentSnapshotResult::failed(
                "Component type does not match Collider snapshot");
            target->set_enabled(value.common.enabled);
            target->set_center(value.common.center);
            target->set_is_trigger(value.common.is_trigger);
            target->set_layer(value.common.layer);
            target->set_contact_enabled(value.common.contact_enabled);
            target->set_friction(value.common.friction);
            target->set_restitution(value.common.restitution);
            if constexpr (std::is_same_v<T, BoxColliderSnapshot>)
                target->set_size(value.size);
            else
                target->set_radius(value.radius);
        } else if constexpr (std::is_same_v<T, UICanvasSnapshot>) {
            auto* target = dynamic_cast<UICanvasComponent*>(&component);
            if (!target || !target->set_data(value.data))
                return ComponentSnapshotResult::failed("Component type does not match UI Canvas snapshot");
        } else if constexpr (std::is_same_v<T, UIRectSnapshot>) {
            auto* target = dynamic_cast<UIRectComponent*>(&component);
            if (!target || !target->set_data(value.data))
                return ComponentSnapshotResult::failed("Component type does not match UI Rect snapshot");
        } else if constexpr (std::is_same_v<T, UIImageSnapshot>) {
            auto* target = dynamic_cast<UIImageComponent*>(&component);
            if (!target || !target->set_data(value.data))
                return ComponentSnapshotResult::failed("Component type does not match UI Image snapshot");
        } else if constexpr (std::is_same_v<T, UITextSnapshot>) {
            auto* target = dynamic_cast<UITextComponent*>(&component);
            if (!target || !target->set_data(value.data))
                return ComponentSnapshotResult::failed("Component type does not match UI Text snapshot");
        } else if constexpr (std::is_same_v<T, UIButtonSnapshot>) {
            auto* target = dynamic_cast<UIButtonComponent*>(&component);
            if (!target || !target->set_data(value.data))
                return ComponentSnapshotResult::failed("Component type does not match UI Button snapshot");
        } else if constexpr (std::is_same_v<T, UIInputFieldSnapshot>) {
            auto* target = dynamic_cast<UIInputFieldComponent*>(&component);
            if (!target || !target->set_data(value.data))
                return ComponentSnapshotResult::failed("Component type does not match UI InputField snapshot");
        } else if constexpr (std::is_same_v<T, RigidbodySnapshot>) {
            auto* target = dynamic_cast<RigidbodyComponent*>(&component);
            if (!target) return ComponentSnapshotResult::failed(
                "Component type does not match Rigidbody snapshot");
            target->set_motion_type(value.motion_type);
            target->set_mass(value.mass);
            target->set_use_gravity(value.use_gravity);
            target->set_linear_damping(value.linear_damping);
            target->set_angular_damping(value.angular_damping);
            target->set_initial_linear_velocity(value.initial_linear_velocity);
            target->set_initial_angular_velocity(value.initial_angular_velocity);
            target->set_freeze_rotation(value.freeze_rotation);
            target->set_enabled(value.enabled);
            target->set_allow_sleep(value.allow_sleep);
            target->set_interpolation(value.interpolation);
            target->set_collision_detection(value.collision_detection);
            target->set_max_linear_velocity(value.max_linear_velocity);
            target->set_max_angular_velocity(value.max_angular_velocity);
            target->set_runtime_sleeping(false);
        }
        return ComponentSnapshotResult::ok();
    }, snapshot);
}

std::size_t estimate_memory_bytes(
    const ComponentSnapshot& snapshot) noexcept {
    std::size_t bytes = sizeof(snapshot);
    std::visit([&](const auto& value) {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, MeshRendererSnapshot>) {
            bytes += value.mesh_ref.uuid.capacity();
            bytes += value.material_ref.uuid.capacity();
            bytes += value.material.texture_slot.capacity();
            if (value.embedded_model) {
                const auto& binding = *value.embedded_model;
                bytes += binding.model.uuid.capacity() + binding.prefab.uuid.capacity() +
                    binding.generation.capacity() + binding.slots.capacity() * sizeof(EmbeddedModelSlot);
                for (const auto& slot : binding.slots)
                    bytes += slot.mesh.uuid.capacity() + slot.slot_id.capacity() + slot.material.uuid.capacity();
                for (const auto& [slot, uuid] : binding.material_overrides)
                    bytes += sizeof(slot) + sizeof(uuid) + slot.capacity() + uuid.capacity();
            }
        } else if constexpr (std::is_same_v<T, ModelSnapshot>) {
            bytes += value.model_ref.uuid.capacity();
            for(const auto& [slot,uuid]:value.material_overrides)bytes+=slot.capacity()+uuid.capacity()+sizeof(slot)+sizeof(uuid);
        } else if constexpr (std::is_same_v<T, UITextSnapshot>) {
            bytes += value.data.utf8_text.capacity() + value.data.font_ref.uuid.capacity();
        } else if constexpr (std::is_same_v<T, UIImageSnapshot>) {
            bytes += value.data.texture_ref.uuid.capacity();
        } else if constexpr (std::is_same_v<T, UIButtonSnapshot>) {
            bytes += value.data.target_graphic_id.value().capacity();
        } else if constexpr (std::is_same_v<T, UIInputFieldSnapshot>) {
            bytes += value.data.initial_text.capacity() + value.data.placeholder.capacity();
        } else if constexpr (std::is_same_v<T, BehaviorSnapshot> ||
                             std::is_same_v<T, ScriptSnapshot>) {
            if constexpr (std::is_same_v<T, BehaviorSnapshot>)
                bytes += value.behavior_type_id.value.capacity();
            else {
                bytes += value.script_asset_uuid.capacity();
                bytes += value.script_type_id.capacity();
            }
            bytes += value.serialized_properties.capacity() *
                sizeof(SerializedBehaviorProperty);
            for (const SerializedBehaviorProperty& property :
                 value.serialized_properties) {
                bytes += property.property_id.capacity();
                std::visit([&](const auto& item) {
                    using V = std::decay_t<decltype(item)>;
                    if constexpr (std::is_same_v<V, std::string>)
                        bytes += item.capacity();
                    else if constexpr (std::is_same_v<V, GameObjectId>)
                        bytes += item.value().capacity();
                    else if constexpr (std::is_same_v<V, BehaviorAssetUuid>)
                        bytes += item.value.capacity();
                }, property.value);
            }
        }
    }, snapshot);
    return bytes;
}

} // namespace sentwin::scene
