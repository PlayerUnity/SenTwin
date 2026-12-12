#pragma once

#include "ComponentProperty.h"
#include "GameObjectId.h"
#include "../assets/registry/AssetRegistry.h"

#include <cstdint>
#include <optional>
#include <string>

class Scene;

namespace sentwin::scene {

using AssetReferenceType = ComponentAssetReferenceKind;

struct AssetReferenceSlot {
    ComponentType component_type = ComponentType::Unknown;
    ComponentPropertyId property_id =
        ComponentPropertyId::MeshRendererMaterialReference;
    std::uint32_t slot_index = 0;
    AssetReferenceType asset_type = AssetReferenceType::Material;
    std::string stable_slot_id; // Material slot identity, independent of the draw order
    std::string embedded_generation;
    bool restore_orphan = false; // Undo of an explicit removal of a retained record

    bool operator==(const AssetReferenceSlot&) const = default;
};

struct AssetReferenceValue {
    std::string uuid;

    bool empty() const noexcept { return uuid.empty(); }
    bool operator==(const AssetReferenceValue&) const = default;
};

enum class AssetReferenceError : std::uint8_t {
    None,
    ObjectMissing,
    ComponentMissing,
    SlotMissing,
    TypeMismatch,
    RuntimeNotificationFailed,
};

struct AssetReferenceResult {
    bool success = false;
    bool missing = false;
    bool changed = false;
    AssetReferenceError error_code = AssetReferenceError::None;
    std::string error;
    std::optional<AssetReferenceValue> value;

    static AssetReferenceResult ok(
        std::optional<AssetReferenceValue> value = std::nullopt,
        bool missing = false,
        bool changed = false);
    static AssetReferenceResult failed(
        AssetReferenceError code,
        std::string message);
};

// Runtime application remains deliberately split by resource kind. Adapters
// may resolve caches or enqueue asynchronous work, but persistent writes never
// invoke Vulkan directly.
class IAssetReferenceRuntimeAdapter {
public:
    virtual ~IAssetReferenceRuntimeAdapter() = default;
    virtual AssetReferenceResult material_reference_changed(
        Scene& scene, const GameObjectId& object_id,
        const AssetReferenceSlot& slot, const AssetReferenceValue& before,
        const AssetReferenceValue& after, std::uint64_t request_generation) = 0;
    virtual AssetReferenceResult mesh_reference_changed(
        Scene& scene, const GameObjectId& object_id,
        const AssetReferenceSlot& slot, const AssetReferenceValue& before,
        const AssetReferenceValue& after, std::uint64_t request_generation) = 0;
    virtual AssetReferenceResult model_reference_changed(
        Scene& scene, const GameObjectId& object_id,
        const AssetReferenceSlot& slot, const AssetReferenceValue& before,
        const AssetReferenceValue& after, std::uint64_t request_generation) = 0;
    virtual AssetReferenceResult texture_reference_changed(
        Scene&, const GameObjectId&, const AssetReferenceSlot&,
        const AssetReferenceValue& before, const AssetReferenceValue& after,
        std::uint64_t) {
        return AssetReferenceResult::ok(after, false, before != after);
    }
};

struct AssetReferenceCommandState {
    std::string project_uuid;
    std::string scene_id;
    std::uint64_t scene_generation = 0;
    GameObjectId game_object_id;
    AssetReferenceSlot slot;
    AssetReferenceValue before;
    AssetReferenceValue after;
    std::uint64_t request_generation = 0;
};

const AssetReferenceSlot* find_asset_reference_slot(
    ComponentType component_type,
    ComponentPropertyId property_id,
    std::uint32_t slot_index = 0) noexcept;
AssetReferenceResult read_asset_reference(
    const Scene& scene,
    const GameObjectId& object_id,
    const AssetReferenceSlot& slot);
AssetReferenceResult validate_asset_reference(
    const Scene& scene,
    const GameObjectId& object_id,
    const AssetReferenceSlot& slot,
    const AssetReferenceValue& value);
AssetReferenceResult validate_asset_reference(
    const AssetReferenceSlot& slot,
    const AssetReferenceValue& value,
    const sentwin::assets::AssetRegistry& source_registry,
    const sentwin::assets::AssetRegistry& artifact_registry);
AssetReferenceResult write_asset_reference(
    Scene& scene,
    const GameObjectId& object_id,
    const AssetReferenceSlot& slot,
    const AssetReferenceValue& value);
AssetReferenceResult notify_asset_reference_changed(
    Scene& scene,
    const GameObjectId& object_id,
    const AssetReferenceSlot& slot,
    const AssetReferenceValue& before,
    const AssetReferenceValue& after,
    std::uint64_t request_generation,
    IAssetReferenceRuntimeAdapter& adapter);

} // namespace sentwin::scene
