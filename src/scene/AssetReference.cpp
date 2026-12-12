#include "AssetReference.h"

#include "GameObject.h"
#include "MeshRendererComponent.h"
#include "ModelComponent.h"
#include "UIImageComponent.h"
#include "Scene.h"

#include <array>
#include <utility>

namespace sentwin::scene {
namespace {

const std::array<AssetReferenceSlot, 5> kSlots{{
    {ComponentType::Model, ComponentPropertyId::ModelMaterialReference, 0,
     AssetReferenceType::Material},
    {ComponentType::MeshRenderer,
     ComponentPropertyId::MeshRendererMaterialReference, 0,
     AssetReferenceType::Material},
    {ComponentType::MeshRenderer,
     ComponentPropertyId::MeshRendererMeshReference, 0,
     AssetReferenceType::Mesh},
    {ComponentType::Model, ComponentPropertyId::ModelReference, 0,
     AssetReferenceType::Model},
    {ComponentType::UIImage, ComponentPropertyId::UIImageTextureReference, 0,
     AssetReferenceType::Texture},
}};

std::optional<AssetReferenceType> reference_type(
    sentwin::assets::AssetType type) noexcept {
    switch (type) {
    case sentwin::assets::AssetType::Material:
        return AssetReferenceType::Material;
    case sentwin::assets::AssetType::Mesh:
        return AssetReferenceType::Mesh;
    case sentwin::assets::AssetType::Model:
        return AssetReferenceType::Model;
    case sentwin::assets::AssetType::Texture:
        return AssetReferenceType::Texture;
    default:
        return std::nullopt;
    }
}

AssetReferenceResult validate_slot(const AssetReferenceSlot& slot) {
    const bool embedded = slot.property_id == ComponentPropertyId::MeshRendererMaterialReference &&
        !slot.stable_slot_id.empty();
    if(slot.property_id==ComponentPropertyId::ModelMaterialReference &&
        (!slot.stable_slot_id.starts_with("model-slot-v1 ") || slot.stable_slot_id.size()>65536))
        return AssetReferenceResult::failed(AssetReferenceError::SlotMissing,"Invalid stable Model material slot");
    if (embedded && (!EmbeddedModelMesh::valid_identity(slot.stable_slot_id) ||
                     !EmbeddedModelMesh::valid_identity(slot.embedded_generation)))
        return AssetReferenceResult::failed(AssetReferenceError::SlotMissing, "Invalid embedded material slot identity");
    if (!embedded && (!slot.embedded_generation.empty() || slot.restore_orphan ||
        (slot.property_id != ComponentPropertyId::ModelMaterialReference && !slot.stable_slot_id.empty())))
        return AssetReferenceResult::failed(AssetReferenceError::SlotMissing,"Unexpected stable slot identity");
    const AssetReferenceSlot* registered = find_asset_reference_slot(
        slot.component_type, slot.property_id, slot.slot_index);
    if (registered == nullptr || registered->asset_type != slot.asset_type)
        return AssetReferenceResult::failed(
            AssetReferenceError::SlotMissing,
            "Asset reference slot is not registered");
    return AssetReferenceResult::ok();
}

} // namespace

AssetReferenceResult AssetReferenceResult::ok(
    std::optional<AssetReferenceValue> value,
    bool missing,
    bool changed) {
    return {true, missing, changed, AssetReferenceError::None, {},
            std::move(value)};
}

AssetReferenceResult AssetReferenceResult::failed(
    AssetReferenceError code,
    std::string message) {
    return {false, false, false, code, std::move(message), std::nullopt};
}

const AssetReferenceSlot* find_asset_reference_slot(
    ComponentType component_type,
    ComponentPropertyId property_id,
    std::uint32_t slot_index) noexcept {
    for (const AssetReferenceSlot& slot : kSlots) {
        if (slot.component_type == component_type &&
            slot.property_id == property_id &&
            slot.slot_index == slot_index) return &slot;
    }
    return nullptr;
}

AssetReferenceResult read_asset_reference(
    const Scene& scene,
    const GameObjectId& object_id,
    const AssetReferenceSlot& slot) {
    if (auto valid = validate_slot(slot); !valid.success) return valid;
    const GameObject* object = scene.game_object(object_id);
    if (object == nullptr)
        return AssetReferenceResult::failed(
            AssetReferenceError::ObjectMissing, "GameObject does not exist");
    if (object->component(slot.component_type) == nullptr)
        return AssetReferenceResult::failed(
            AssetReferenceError::ComponentMissing,
            "GameObject does not contain the asset reference component");
    if (slot.property_id == ComponentPropertyId::ModelReference)
        return AssetReferenceResult::ok(AssetReferenceValue{
            object->component<ModelComponent>()->model_ref().uuid});
    if(slot.property_id==ComponentPropertyId::ModelMaterialReference) {
        const auto& values=object->component<ModelComponent>()->material_overrides();
        const auto value=values.find(slot.stable_slot_id);
        return AssetReferenceResult::ok(AssetReferenceValue{value==values.end()?std::string{}:value->second});
    }
    if (slot.property_id == ComponentPropertyId::UIImageTextureReference)
        return AssetReferenceResult::ok(AssetReferenceValue{
            object->component<UIImageComponent>()->data().texture_ref.uuid});
    const auto* renderer = object->component<MeshRendererComponent>();
    if (const auto& embedded = renderer->embedded_model()) {
        if (slot.property_id == ComponentPropertyId::MeshRendererMaterialReference &&
            embedded->generation == slot.embedded_generation) {
            const auto found = embedded->material_overrides.find(slot.stable_slot_id);
            if (found != embedded->material_overrides.end())
                return AssetReferenceResult::ok(AssetReferenceValue{found->second});
            if (embedded->find_slot(slot.stable_slot_id) || slot.restore_orphan)
                return AssetReferenceResult::ok(AssetReferenceValue{});
        }
        return AssetReferenceResult::failed(AssetReferenceError::SlotMissing,
            "Embedded Model geometry or material slot is unavailable");
    }
    if (!slot.embedded_generation.empty())
        return AssetReferenceResult::failed(AssetReferenceError::SlotMissing, "Embedded renderer was replaced");
    if (slot.property_id ==
        ComponentPropertyId::MeshRendererMeshReference)
        return AssetReferenceResult::ok(
            AssetReferenceValue{renderer->mesh().handle.uuid});
    return AssetReferenceResult::ok(
        AssetReferenceValue{renderer->material_ref().handle.uuid});
}

AssetReferenceResult validate_asset_reference(
    const AssetReferenceSlot& slot,
    const AssetReferenceValue& value,
    const sentwin::assets::AssetRegistry& source_registry,
    const sentwin::assets::AssetRegistry& artifact_registry) {
    if (auto valid = validate_slot(slot); !valid.success) return valid;
    if (value.empty()) return AssetReferenceResult::ok(value);
    const sentwin::assets::AssetRegistryEntry* entry =
        artifact_registry.find_by_uuid(value.uuid);
    if (entry == nullptr) entry = source_registry.find_by_uuid(value.uuid);
    if (entry == nullptr)
        return AssetReferenceResult::ok(value, true);
    const auto actual = reference_type(entry->type);
    if (!actual || *actual != slot.asset_type)
        return AssetReferenceResult::failed(
            AssetReferenceError::TypeMismatch,
            "Asset UUID type does not match the reference slot");
    return AssetReferenceResult::ok(value, entry->missing);
}

AssetReferenceResult validate_asset_reference(
    const Scene& scene,
    const GameObjectId& object_id,
    const AssetReferenceSlot& slot,
    const AssetReferenceValue& value) {
    const auto current = read_asset_reference(scene, object_id, slot);
    if (!current.success) return current;
    if (!slot.embedded_generation.empty() && scene.asset_manager().project_context().runtime_read_only)
        return AssetReferenceResult::failed(AssetReferenceError::SlotMissing, "Model Prefab authoring requires a writable Scene");
    if (!slot.embedded_generation.empty() && !value.empty()) {
        const auto& binding = *scene.embedded_model_renderer(object_id)->embedded_model();
        const auto* row = scene.asset_manager().persistent_artifact_registry().find_model_prefab(binding.prefab.uuid);
        const auto* target = binding.find_slot(slot.stable_slot_id);
        const bool matching_source = row && row->uuid == binding.model.uuid &&
            row->model_generation == binding.generation;
        if (!EmbeddedModelMesh::valid_identity(value.uuid) ||
            (!slot.restore_orphan && (!matching_source || !target || !scene.matches_embedded_material_slot(object_id, *target))))
            return AssetReferenceResult::failed(AssetReferenceError::SlotMissing, "Embedded material slot is missing or orphaned");
    }
    return validate_asset_reference(
        slot, value, scene.asset_manager().asset_registry(),
        scene.asset_manager().artifact_registry());
}

AssetReferenceResult write_asset_reference(
    Scene& scene,
    const GameObjectId& object_id,
    const AssetReferenceSlot& slot,
    const AssetReferenceValue& value) {
    auto valid = validate_asset_reference(scene, object_id, slot, value);
    if (!valid.success) return valid;
    auto before = read_asset_reference(scene, object_id, slot);
    if (!before.success) return before;
    if (*before.value == value)
        return AssetReferenceResult::ok(value, valid.missing, false);
    GameObject* object = scene.game_object(object_id);
    if (slot.property_id == ComponentPropertyId::ModelReference) {
        object->component<ModelComponent>()->set_model_ref(
            AssetHandle{value.uuid});
    } else if(slot.property_id==ComponentPropertyId::ModelMaterialReference) {
        object->component<ModelComponent>()->set_material_override(slot.stable_slot_id,value.uuid);
    } else if (slot.property_id == ComponentPropertyId::UIImageTextureReference) {
        auto data = object->component<UIImageComponent>()->data();
        data.texture_ref.uuid = value.uuid;
        if (!object->component<UIImageComponent>()->set_data(data))
            return AssetReferenceResult::failed(
                AssetReferenceError::RuntimeNotificationFailed,
                "UI Image rejected Texture reference data");
    } else if (slot.property_id ==
               ComponentPropertyId::MeshRendererMeshReference) {
        object->component<MeshRendererComponent>()->mesh().handle.uuid =
            value.uuid;
    } else if (!slot.embedded_generation.empty()) {
        object->component<MeshRendererComponent>()->set_embedded_material_override(slot.stable_slot_id, value.uuid);
    } else {
        object->component<MeshRendererComponent>()
            ->material_ref().handle.uuid = value.uuid;
    }
    return AssetReferenceResult::ok(value, valid.missing, true);
}

AssetReferenceResult notify_asset_reference_changed(
    Scene& scene,
    const GameObjectId& object_id,
    const AssetReferenceSlot& slot,
    const AssetReferenceValue& before,
    const AssetReferenceValue& after,
    std::uint64_t request_generation,
    IAssetReferenceRuntimeAdapter& adapter) {
    switch (slot.asset_type) {
    case AssetReferenceType::Material:
        return adapter.material_reference_changed(
            scene, object_id, slot, before, after, request_generation);
    case AssetReferenceType::Mesh:
        return adapter.mesh_reference_changed(
            scene, object_id, slot, before, after, request_generation);
    case AssetReferenceType::Model:
        return adapter.model_reference_changed(
            scene, object_id, slot, before, after, request_generation);
    case AssetReferenceType::Texture:
        return adapter.texture_reference_changed(
            scene, object_id, slot, before, after, request_generation);
    }
    return AssetReferenceResult::failed(
        AssetReferenceError::RuntimeNotificationFailed,
        "Unknown asset reference type");
}

} // namespace sentwin::scene
