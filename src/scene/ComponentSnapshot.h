#pragma once

#include "Material.h"
#include "Transform.h"
#include "Component.h"
#include "BehaviorComponent.h"
#include "ScriptComponent.h"
#include "../assets/AssetHandle.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace nexus::scene {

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
};
struct ModelSnapshot {
    AssetHandle model_ref;
    std::uint32_t version = kComponentSnapshotVersion;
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
struct ScriptSnapshot {
    std::string script_asset_uuid;
    std::string script_type_id;
    bool enabled = true;
    std::vector<SerializedBehaviorProperty> serialized_properties;
    std::uint32_t version = kComponentSnapshotVersion;
};

using ComponentSnapshot = std::variant<
    TransformSnapshot,
    MeshRendererSnapshot,
    ModelSnapshot,
    CameraSnapshot,
    DirectionalLightSnapshot,
    BehaviorSnapshot,
    ScriptSnapshot>;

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

} // namespace nexus::scene
