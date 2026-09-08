#include "ComponentSnapshot.h"

#include "CameraComponent.h"
#include "DirectionalLightComponent.h"
#include "MeshRendererComponent.h"
#include "ModelComponent.h"
#include "TransformComponent.h"

#include <cmath>
#include <type_traits>

namespace nexus::scene {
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
        else
            return ComponentType::DirectionalLight;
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
                value->material()};
        break;
    case ComponentType::Model:
        if (const auto* value = dynamic_cast<const ModelComponent*>(&component))
            return ModelSnapshot{value->model_ref()};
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
            return DirectionalLightSnapshot{value->color(), value->intensity()};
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
                value.color.z < 0.0f || value.intensity < 0.0f)
                return ComponentSnapshotResult::failed(
                    "Directional light snapshot contains invalid values");
        } else if constexpr (std::is_same_v<T, MeshRendererSnapshot>) {
            if (!finite_vector(value.material.base_color) ||
                !std::isfinite(value.material.roughness) ||
                !std::isfinite(value.material.metallic))
                return ComponentSnapshotResult::failed(
                    "Mesh renderer snapshot contains invalid material values");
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
        } else if constexpr (std::is_same_v<T, ModelSnapshot>) {
            auto* target = dynamic_cast<ModelComponent*>(&component);
            if (!target) return ComponentSnapshotResult::failed(
                "Component type does not match Model snapshot");
            target->set_model_ref(value.model_ref);
            target->set_runtime_instance(nullptr);
        } else if constexpr (std::is_same_v<T, CameraSnapshot>) {
            auto* target = dynamic_cast<CameraComponent*>(&component);
            if (!target) return ComponentSnapshotResult::failed(
                "Component type does not match Camera snapshot");
            target->set_field_of_view_degrees(value.field_of_view_degrees);
            target->set_near_plane(value.near_plane);
            target->set_far_plane(value.far_plane);
        } else {
            auto* target = dynamic_cast<DirectionalLightComponent*>(&component);
            if (!target) return ComponentSnapshotResult::failed(
                "Component type does not match DirectionalLight snapshot");
            target->set_color(value.color);
            target->set_intensity(value.intensity);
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
        } else if constexpr (std::is_same_v<T, ModelSnapshot>) {
            bytes += value.model_ref.uuid.capacity();
        }
    }, snapshot);
    return bytes;
}

} // namespace nexus::scene
