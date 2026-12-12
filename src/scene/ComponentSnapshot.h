#pragma once

#include "Material.h"
#include "Transform.h"
#include "Component.h"
#include "BehaviorComponent.h"
#include "ScriptComponent.h"
#include "RigidbodyComponent.h"
#include "UICanvasComponent.h"
#include "UIRectComponent.h"
#include "UIImageComponent.h"
#include "UITextComponent.h"
#include "UIButtonComponent.h"
#include "UIInputFieldComponent.h"
#include "PointLightComponent.h"
#include "SpotLightComponent.h"
#include "ModelMaterialSlot.h"
#include "EmbeddedModelMesh.h"
#include "../assets/AssetHandle.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace sentwin::scene {

inline constexpr std::uint32_t kComponentSnapshotVersion = 1;

struct TransformSnapshot {
    Transform local;
    std::uint32_t version = kComponentSnapshotVersion;
};
struct MeshRendererSnapshot {
    AssetHandle mesh_ref;
    AssetHandle material_ref;
    Material material;
    std::uint32_t version = kComponentSnapshotVersion;
    std::optional<EmbeddedModelMesh> embedded_model;
};
struct ModelSnapshot {
    AssetHandle model_ref;
    std::uint32_t version = kComponentSnapshotVersion;
    ModelMaterialOverrides material_overrides;
};
struct CameraSnapshot {
    float field_of_view_degrees = 45.0f;
    float near_plane = 0.1f;
    float far_plane = 10000.0f;
    std::uint32_t version = kComponentSnapshotVersion;
};
struct DirectionalLightSnapshot {
    glm::vec3 color{1.0f, 0.96f, 0.84f};
    float intensity = 1.0f;
    bool cast_shadows = true;
    float shadow_strength = 1.0f;
    float shadow_bias = 0.001f;
    float shadow_normal_bias = 0.02f;
    float shadow_distance = 100.0f;
    std::uint32_t shadow_resolution = 2048;
    std::uint32_t version = kComponentSnapshotVersion;
};
struct BehaviorSnapshot {
    BehaviorTypeId behavior_type_id;
    bool enabled = true;
    std::vector<SerializedBehaviorProperty> serialized_properties;
    std::int32_t execution_order = 0;
    std::uint32_t version = kComponentSnapshotVersion;
};
struct PointLightSnapshot {
    PointLightData data;
    std::uint32_t version = kComponentSnapshotVersion;
};
struct SpotLightSnapshot {
    SpotLightData data;
    std::uint32_t version = kComponentSnapshotVersion;
};
struct ScriptSnapshot {
    std::string script_asset_uuid;
    std::string script_type_id;
    bool enabled = true;
    std::vector<SerializedBehaviorProperty> serialized_properties;
    std::uint32_t version = kComponentSnapshotVersion;
};
struct ColliderSnapshotCommon {
    bool enabled = true;
    glm::vec3 center{0.0f};
    bool is_trigger = false;
    std::uint32_t layer = 0;
    bool contact_enabled = true;
    float friction = 0.2f;
    float restitution = 0.0f;
};
struct BoxColliderSnapshot {
    ColliderSnapshotCommon common;
    glm::vec3 size{1.0f};
    std::uint32_t version = kComponentSnapshotVersion;
};
struct SphereColliderSnapshot {
    ColliderSnapshotCommon common;
    float radius = 0.5f;
    std::uint32_t version = kComponentSnapshotVersion;
};
struct RigidbodySnapshot {
    RigidbodyMotionType motion_type = RigidbodyMotionType::Dynamic;
    float mass = 1.0f;
    bool use_gravity = true;
    float linear_damping = 0.05f;
    float angular_damping = 0.05f;
    glm::vec3 initial_linear_velocity{0.0f};
    glm::vec3 initial_angular_velocity{0.0f};
    bool freeze_rotation = false;
    bool enabled = true;
    std::uint32_t version = kComponentSnapshotVersion;
    bool allow_sleep = true;
    RigidbodyInterpolation interpolation = RigidbodyInterpolation::None;
    RigidbodyCollisionDetection collision_detection = RigidbodyCollisionDetection::Discrete;
    float max_linear_velocity = 500.0f;
    float max_angular_velocity = 47.12389f;
};
struct UICanvasSnapshot {
    sentwin::runtime::ui::UiCanvasData data{};
    std::uint32_t data_version = UICanvasComponent::kDataVersion;
    std::uint32_t version = kComponentSnapshotVersion;
};
struct UIRectSnapshot {
    sentwin::runtime::ui::UiRectData data{};
    std::uint32_t data_version = UIRectComponent::kDataVersion;
    std::uint32_t version = kComponentSnapshotVersion;
};
struct UIImageSnapshot {
    sentwin::runtime::ui::UiImageData data{};
    std::uint32_t data_version = UIImageComponent::kDataVersion;
    std::uint32_t version = kComponentSnapshotVersion;
};
struct UITextSnapshot {
    sentwin::runtime::ui::UiTextData data{};
    std::uint32_t data_version = UITextComponent::kDataVersion;
    std::uint32_t version = kComponentSnapshotVersion;
};
struct UIButtonSnapshot {
    sentwin::runtime::ui::UiButtonData data{};
    std::uint32_t data_version = UIButtonComponent::kDataVersion;
    std::uint32_t version = kComponentSnapshotVersion;
};

struct UIInputFieldSnapshot {
    sentwin::runtime::ui::UiInputFieldData data{};
    std::uint32_t data_version = UIInputFieldComponent::kDataVersion;
    std::uint32_t version = kComponentSnapshotVersion;
};

using ComponentSnapshot = std::variant<
    TransformSnapshot,
    MeshRendererSnapshot,
    ModelSnapshot,
    CameraSnapshot,
    DirectionalLightSnapshot,
    BehaviorSnapshot,
    ScriptSnapshot,
    BoxColliderSnapshot,
    SphereColliderSnapshot,
    RigidbodySnapshot,
    UICanvasSnapshot,
    UIRectSnapshot,
    UIImageSnapshot,
    UITextSnapshot,
    UIButtonSnapshot,
    UIInputFieldSnapshot,
    PointLightSnapshot,
    SpotLightSnapshot>;

ComponentType component_type(const ComponentSnapshot& snapshot) noexcept;

struct ComponentSnapshotResult {
    bool success = false;
    std::string error;

    static ComponentSnapshotResult ok() { return {true, {}}; }
    static ComponentSnapshotResult failed(std::string message) {
        return {false, std::move(message)};
    }
};

std::optional<ComponentSnapshot> capture_component_snapshot(
    const Component& component,
    std::string* error = nullptr);
// Restores serialized values into an already-existing, matching component.
// It never adds, removes, or replaces a component.
ComponentSnapshotResult restore_component_snapshot(
    Component& component,
    const ComponentSnapshot& snapshot);
ComponentSnapshotResult validate_component_snapshot(
    const ComponentSnapshot& snapshot);
std::size_t estimate_memory_bytes(
    const ComponentSnapshot& snapshot) noexcept;
bool script_snapshot_equal(
    const ScriptSnapshot& left,
    const ScriptSnapshot& right) noexcept;

} // namespace sentwin::scene
