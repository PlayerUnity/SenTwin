#include "../../src/scene/CameraComponent.h"
#include "../../src/scene/AssetReference.h"
#include "../../src/scene/ComponentPropertyRegistry.h"
#include "../../src/scene/DirectionalLightComponent.h"
#include "../../src/scene/GameObject.h"
#include "../../src/scene/MeshRendererComponent.h"
#include "../../src/scene/ModelComponent.h"
#include "../../src/scene/Scene.h"
#include "../../src/scene/ColliderComponent.h"
#include "../../src/scene/ScriptComponent.h"
#include "../../src/scene/UIRectComponent.h"
#include "../../src/scene/UIImageComponent.h"
#include "../../src/scene/UIButtonComponent.h"
#include "../../src/scene/UITextComponent.h"
#include "../../src/scene/UICanvasComponent.h"
#include "../../src/core/Log.h"
#include "../../src/editor/ComponentPropertyCommand.h"
#include "../../src/editor/SetMaterialReferenceCommand.h"
#include "../../src/editor/SetMeshReferenceCommand.h"
#include "../../src/editor/SetModelReferenceCommand.h"
#include "../../src/editor/AssetReferenceDropRouting.h"
#include "../../src/editor/EditorCommandStack.h"
#include "../../src/editor/EditorTransaction.h"
#include "../../src/editor/ScriptInspectorModel.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>

namespace {
bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

class PropertyResolver final :
    public sentwin::editor::IComponentPropertyCommandTargetResolver {
public:
    explicit PropertyResolver(Scene& scene) : scene_(scene) {}

    sentwin::editor::EditorCommandResult validate_component_property(
        const GameObjectId& object_id,
        ComponentType component_type,
        sentwin::scene::ComponentPropertyId property_id,
        const sentwin::scene::ComponentPropertyValue& value) const override {
        return convert(sentwin::scene::validate_property_value(
            scene_, object_id, component_type, property_id, value));
    }

    sentwin::editor::EditorCommandResult write_component_property(
        const GameObjectId& object_id,
        ComponentType component_type,
        sentwin::scene::ComponentPropertyId property_id,
        const sentwin::scene::ComponentPropertyValue& value) override {
        return convert(sentwin::scene::write_property(
            scene_, object_id, component_type, property_id, value));
    }

    sentwin::editor::EditorCommandResult validate_script_component_snapshot(
        const GameObjectId& object_id,
        const sentwin::scene::ScriptSnapshot& snapshot) const override {
        const auto* object = scene_.game_object(object_id);
        if (!object)
            return sentwin::editor::EditorCommandResult::failed(
                "missing object", sentwin::editor::EditorCommandError::TargetMissing);
        if (!object->component<sentwin::scene::ScriptComponent>())
            return sentwin::editor::EditorCommandResult::failed(
                "missing script", sentwin::editor::EditorCommandError::ComponentMissing);
        const auto checked = sentwin::scene::validate_component_snapshot(snapshot);
        return checked.success ? sentwin::editor::EditorCommandResult::ok()
            : sentwin::editor::EditorCommandResult::failed(
                  checked.error, sentwin::editor::EditorCommandError::InvalidProperty);
    }

    sentwin::editor::EditorCommandResult write_script_component_snapshot(
        const GameObjectId& object_id,
        const sentwin::scene::ScriptSnapshot& snapshot) override {
        if (auto checked = validate_script_component_snapshot(
                object_id, snapshot); !checked.success) return checked;
        auto* component = scene_.game_object(object_id)
            ->component<sentwin::scene::ScriptComponent>();
        const auto restored = sentwin::scene::restore_component_snapshot(
            *component, snapshot);
        if (!restored.success)
            return sentwin::editor::EditorCommandResult::failed(restored.error);
        scene_.notify_game_object_changed(object_id);
        return sentwin::editor::EditorCommandResult::ok();
    }

private:
    static sentwin::editor::EditorCommandResult convert(
        const sentwin::scene::ComponentPropertyAccessResult& result) {
        using Access = sentwin::scene::ComponentPropertyAccessError;
        using Error = sentwin::editor::EditorCommandError;
        if (result.success) return sentwin::editor::EditorCommandResult::ok();
        Error error = Error::InvalidProperty;
        if (result.error_code == Access::ObjectMissing)
            error = Error::TargetMissing;
        else if (result.error_code == Access::ComponentMissing)
            error = Error::ComponentMissing;
        return sentwin::editor::EditorCommandResult::failed(result.error, error);
    }

    Scene& scene_;
};

class ReferenceAdapter final :
    public sentwin::scene::IAssetReferenceRuntimeAdapter {
public:
    sentwin::scene::AssetReferenceResult material_reference_changed(
        Scene&, const GameObjectId&, const sentwin::scene::AssetReferenceSlot&,
        const sentwin::scene::AssetReferenceValue&,
        const sentwin::scene::AssetReferenceValue& after,
        std::uint64_t generation) override {
        material_generation = generation;
        return sentwin::scene::AssetReferenceResult::ok(after);
    }
    sentwin::scene::AssetReferenceResult mesh_reference_changed(
        Scene&, const GameObjectId&, const sentwin::scene::AssetReferenceSlot&,
        const sentwin::scene::AssetReferenceValue&,
        const sentwin::scene::AssetReferenceValue& after,
        std::uint64_t generation) override {
        mesh_generation = generation;
        return sentwin::scene::AssetReferenceResult::ok(after);
    }
    sentwin::scene::AssetReferenceResult model_reference_changed(
        Scene&, const GameObjectId&, const sentwin::scene::AssetReferenceSlot&,
        const sentwin::scene::AssetReferenceValue&,
        const sentwin::scene::AssetReferenceValue& after,
        std::uint64_t generation) override {
        model_generation = generation;
        return sentwin::scene::AssetReferenceResult::ok(after);
    }
    std::uint64_t material_generation = 0;
    std::uint64_t mesh_generation = 0;
    std::uint64_t model_generation = 0;
};

class MaterialCommandResolver final :
    public sentwin::editor::ISetMaterialReferenceCommandTargetResolver {
public:
    explicit MaterialCommandResolver(Scene& scene) : scene_(scene) {}

    sentwin::editor::EditorCommandResult validate_material_reference(
        const GameObjectId& id, const sentwin::scene::AssetReferenceSlot& slot,
        const sentwin::scene::AssetReferenceValue& value) const override {
        if (value.uuid == "material:default")
            return sentwin::editor::EditorCommandResult::failed(
                "Default is runtime-only",
                sentwin::editor::EditorCommandError::InvalidProperty);
        const auto result = sentwin::scene::validate_asset_reference(
            scene_, id, slot, value);
        if (result.success) return sentwin::editor::EditorCommandResult::ok();
        auto error = sentwin::editor::EditorCommandError::InvalidProperty;
        if (result.error_code == sentwin::scene::AssetReferenceError::ObjectMissing)
            error = sentwin::editor::EditorCommandError::TargetMissing;
        else if (result.error_code ==
                 sentwin::scene::AssetReferenceError::ComponentMissing)
            error = sentwin::editor::EditorCommandError::ComponentMissing;
        return sentwin::editor::EditorCommandResult::failed(result.error, error);
    }

    sentwin::editor::EditorCommandResult write_material_reference(
        const GameObjectId& id, const sentwin::scene::AssetReferenceSlot& slot,
        const sentwin::scene::AssetReferenceValue& value) override {
        const auto result = sentwin::scene::write_asset_reference(
            scene_, id, slot, value);
        if (!result.success)
            return sentwin::editor::EditorCommandResult::failed(result.error);
        if (result.changed &&
            !scene_.resolve_material_reference_binding(id, slot.slot_index))
            return sentwin::editor::EditorCommandResult::failed(
                "Runtime binding failed");
        return sentwin::editor::EditorCommandResult::ok();
    }

private:
    Scene& scene_;
};

class MeshCommandResolver final :
    public sentwin::editor::ISetMeshReferenceCommandTargetResolver {
public:
    explicit MeshCommandResolver(Scene& scene) : scene_(scene) {}
    sentwin::editor::EditorCommandResult validate_mesh_reference(
        const GameObjectId& id, const sentwin::scene::AssetReferenceSlot& slot,
        const sentwin::scene::AssetReferenceValue& value) const override {
        const auto result = sentwin::scene::validate_asset_reference(
            scene_, id, slot, value);
        if (result.success) return sentwin::editor::EditorCommandResult::ok();
        auto error = sentwin::editor::EditorCommandError::InvalidProperty;
        if (result.error_code == sentwin::scene::AssetReferenceError::ObjectMissing)
            error = sentwin::editor::EditorCommandError::TargetMissing;
        else if (result.error_code ==
                 sentwin::scene::AssetReferenceError::ComponentMissing)
            error = sentwin::editor::EditorCommandError::ComponentMissing;
        return sentwin::editor::EditorCommandResult::failed(result.error, error);
    }
    sentwin::editor::EditorCommandResult write_mesh_reference(
        const GameObjectId& id, const sentwin::scene::AssetReferenceSlot& slot,
        const sentwin::scene::AssetReferenceValue& value) override {
        const auto write = sentwin::scene::write_asset_reference(
            scene_, id, slot, value);
        if (!write.success)
            return sentwin::editor::EditorCommandResult::failed(write.error);
        if (!write.changed) return sentwin::editor::EditorCommandResult::ok();
        const std::uint64_t generation =
            scene_.mesh_reference_request_generation(id) + 1;
        if (!scene_.resolve_mesh_reference_binding(
                id, slot.slot_index, generation))
            return sentwin::editor::EditorCommandResult::failed(
                "Mesh runtime binding failed");
        return sentwin::editor::EditorCommandResult::ok();
    }
private:
    Scene& scene_;
};

class ModelCommandResolver final :
    public sentwin::editor::ISetModelReferenceCommandTargetResolver {
public:
    explicit ModelCommandResolver(Scene& scene) : scene_(scene) {}
    sentwin::editor::EditorCommandResult validate_model_reference(
        const GameObjectId& id, const sentwin::scene::AssetReferenceSlot& slot,
        const sentwin::scene::AssetReferenceValue& value) const override {
        const auto result = sentwin::scene::validate_asset_reference(
            scene_, id, slot, value);
        if (result.success) return sentwin::editor::EditorCommandResult::ok();
        auto error = sentwin::editor::EditorCommandError::InvalidProperty;
        if (result.error_code == sentwin::scene::AssetReferenceError::ObjectMissing)
            error = sentwin::editor::EditorCommandError::TargetMissing;
        else if (result.error_code == sentwin::scene::AssetReferenceError::ComponentMissing)
            error = sentwin::editor::EditorCommandError::ComponentMissing;
        return sentwin::editor::EditorCommandResult::failed(result.error, error);
    }
    sentwin::editor::EditorCommandResult switch_model_reference(
        const GameObjectId& id, const sentwin::scene::AssetReferenceSlot& slot,
        const sentwin::scene::AssetReferenceValue& value,
        std::uint64_t* generation) override {
        const auto before = sentwin::scene::read_asset_reference(scene_, id, slot);
        if (!before.success || !before.value)
            return sentwin::editor::EditorCommandResult::failed(before.error);
        if (*before.value == value) return sentwin::editor::EditorCommandResult::ok();
        if (!scene_.detach_model_runtime_for_reference_change(id))
            return sentwin::editor::EditorCommandResult::failed("Detach failed");
        const auto write = sentwin::scene::write_asset_reference(scene_, id, slot, value);
        if (!write.success)
            return sentwin::editor::EditorCommandResult::failed(write.error);
        const auto next = scene_.queue_model_reference_runtime(id);
        if (generation) *generation = next;
        return next ? sentwin::editor::EditorCommandResult::ok()
                    : sentwin::editor::EditorCommandResult::failed("Queue failed");
    }
private:
    Scene& scene_;
};
} // namespace

int main() {
    using namespace sentwin::scene;
    bool passed = true;
    using sentwin::editor::AssetReferenceDropAction;
    using sentwin::editor::AssetReferenceDropTarget;
    using sentwin::editor::ProjectAssetDragKind;
    using sentwin::editor::route_asset_reference_drop;
    passed &= require(
        route_asset_reference_drop({ProjectAssetDragKind::Material,
            AssetReferenceDropTarget::InspectorMaterial, true, false, false}) ==
            AssetReferenceDropAction::SetMaterialReference &&
        route_asset_reference_drop({ProjectAssetDragKind::Model,
            AssetReferenceDropTarget::InspectorModel, false, true, false}) ==
            AssetReferenceDropAction::SetModelReference &&
        route_asset_reference_drop({ProjectAssetDragKind::Model,
            AssetReferenceDropTarget::SceneBlank, false, false, false}) ==
            AssetReferenceDropAction::CreateModelObject &&
        route_asset_reference_drop({ProjectAssetDragKind::Mesh,
            AssetReferenceDropTarget::InspectorMesh, true, false, false}) ==
            AssetReferenceDropAction::Reject &&
        route_asset_reference_drop({ProjectAssetDragKind::Material,
            AssetReferenceDropTarget::InspectorModel, false, true, false}) ==
            AssetReferenceDropAction::Reject,
        "Asset reference UI routing accepted an invalid type or target");
    Log::init(std::filesystem::temp_directory_path() /
              "SenTwinComponentPropertyRegistryTestLogs");
    Scene scene;
    scene.create_empty_scene();

    GameObject& camera_object = scene.create_game_object("Registry Camera");
    camera_object.add_component<CameraComponent>();
    const GameObjectId camera_id = camera_object.id();
    const ComponentPropertyDescriptor* fov = find_property(
        ComponentType::Camera,
        ComponentPropertyId::CameraFieldOfViewDegrees);
    passed &= require(
        fov && fov->display_name == "Field of View" && fov->readable &&
        fov->writable && fov->value_range &&
        has_change_impact(fov->change_impact,
                          ComponentPropertyChangeImpact::Camera) &&
        fov->version == kComponentPropertySchemaVersion,
        "Camera FOV registration is incomplete");
    passed &= require(
        find_property(ComponentType::Model,
                      ComponentPropertyId::CameraFieldOfViewDegrees) == nullptr,
        "Property identity was accepted for the wrong ComponentType");

    const std::uint64_t before_generation = scene.content_generation();
    auto write = write_property(
        scene, camera_id, ComponentType::Camera,
        ComponentPropertyId::CameraFieldOfViewDegrees,
        ComponentPropertyValue{72.0f});
    auto read = read_property(
        scene, camera_id, ComponentType::Camera,
        ComponentPropertyId::CameraFieldOfViewDegrees);
    passed &= require(
        write.success && write.changed && read.success &&
        std::get<float>(*read.value) == 72.0f &&
        scene.game_camera().field_of_view_degrees == 72.0f &&
        scene.content_generation() == before_generation + 1,
        "Camera property write did not use the unified notification path");

    const float before_invalid =
        camera_object.component<CameraComponent>()->field_of_view_degrees();
    auto invalid_type = write_property(
        scene, camera_id, ComponentType::Camera,
        ComponentPropertyId::CameraFieldOfViewDegrees,
        ComponentPropertyValue{std::int32_t{90}});
    auto invalid_range = write_property(
        scene, camera_id, ComponentType::Camera,
        ComponentPropertyId::CameraFieldOfViewDegrees,
        ComponentPropertyValue{180.0f});
    passed &= require(
        !invalid_type.success &&
        invalid_type.error_code == ComponentPropertyAccessError::TypeMismatch &&
        !invalid_range.success &&
        invalid_range.error_code == ComponentPropertyAccessError::OutOfRange &&
        camera_object.component<CameraComponent>()->field_of_view_degrees() ==
            before_invalid,
        "Invalid property write partially changed the component");

    GameObject& light_object = scene.create_game_object("Registry Light");
    light_object.add_component<DirectionalLightComponent>();
    const auto light_write = write_property(
        scene, light_object.id(), ComponentType::DirectionalLight,
        ComponentPropertyId::DirectionalLightColor,
        ComponentPropertyValue{glm::vec3(0.2f, 0.3f, 0.4f)});
    passed &= require(
        light_write.success &&
        scene.directional_light().color == glm::vec3(0.2f, 0.3f, 0.4f),
        "Directional light notification did not synchronize Scene lighting");
    const SceneRenderData& render_data = scene.extract_render_data();
    passed &= require(
        render_data.camera.field_of_view_degrees == 72.0f &&
        render_data.directional_light.color == glm::vec3(0.2f, 0.3f, 0.4f) &&
        render_data.generation == scene.content_generation(),
        "Camera or Lighting property did not reach SceneRenderData");

    const auto* shadow_resolution_descriptor = find_property(
        ComponentType::DirectionalLight,
        ComponentPropertyId::DirectionalLightShadowResolution);
    const std::uint64_t lighting_before_shadow = scene.lighting_generation();
    const std::uint64_t settings_before_shadow =
        scene.shadow_settings_generation();
    const auto shadow_write = write_property(
        scene, light_object.id(), ComponentType::DirectionalLight,
        ComponentPropertyId::DirectionalLightShadowDistance,
        ComponentPropertyValue{250.0f});
    const auto resolution_write = write_property(
        scene, light_object.id(), ComponentType::DirectionalLight,
        ComponentPropertyId::DirectionalLightShadowResolution,
        ComponentPropertyValue{std::uint32_t{4096}});
    const auto invalid_resolution = write_property(
        scene, light_object.id(), ComponentType::DirectionalLight,
        ComponentPropertyId::DirectionalLightShadowResolution,
        ComponentPropertyValue{std::uint32_t{1536}});
    passed &= require(
        shadow_resolution_descriptor && shadow_write.success &&
        resolution_write.success && !invalid_resolution.success &&
        invalid_resolution.error_code == ComponentPropertyAccessError::InvalidValue &&
        scene.lighting_generation() == lighting_before_shadow + 2 &&
        scene.shadow_settings_generation() == settings_before_shadow + 2 &&
        scene.extract_render_data().directional_light.shadow_distance == 250.0f &&
        scene.extract_render_data().directional_light.shadow_resolution == 4096,
        "Directional shadow settings validation or generation propagation failed");

    const auto shadow_scene_path = std::filesystem::temp_directory_path() /
        "SenTwinDirectionalShadowSettings.scene";
    passed &= require(scene.save_to_file(shadow_scene_path),
        "Directional shadow settings Scene could not be saved");
    Scene reopened_shadow_scene;
    passed &= require(reopened_shadow_scene.load_from_file(shadow_scene_path),
        "Directional shadow settings Scene could not be reopened");
    const auto* reopened_light_object = reopened_shadow_scene.game_object(
        light_object.id());
    const auto* reopened_light = reopened_light_object
        ? reopened_light_object->component<DirectionalLightComponent>() : nullptr;
    passed &= require(reopened_light &&
        reopened_light->shadow_distance() == 250.0f &&
        reopened_light->shadow_resolution() == 4096,
        "Directional shadow settings did not survive Scene save/load");

    nlohmann::json legacy_shadow_scene;
    if (std::ifstream input(shadow_scene_path); input.is_open())
        input >> legacy_shadow_scene;
    for (auto& object_json : legacy_shadow_scene["game_objects"])
        for (auto& component_json : object_json["components"])
            if (component_json.value("type", "") == "DirectionalLight") {
                component_json.erase("cast_shadows");
                component_json.erase("shadow_strength");
                component_json.erase("shadow_bias");
                component_json.erase("shadow_normal_bias");
                component_json.erase("shadow_distance");
                component_json.erase("shadow_resolution");
            }
    { std::ofstream output(shadow_scene_path); output << legacy_shadow_scene.dump(2); }
    Scene legacy_shadow_loaded;
    passed &= require(legacy_shadow_loaded.load_from_file(shadow_scene_path),
        "Legacy DirectionalLight Scene could not be reopened");
    const auto* legacy_light_object = legacy_shadow_loaded.game_object(
        light_object.id());
    const auto* legacy_light = legacy_light_object
        ? legacy_light_object->component<DirectionalLightComponent>() : nullptr;
    passed &= require(legacy_light && legacy_light->cast_shadows() &&
        legacy_light->shadow_strength() == 1.0f &&
        legacy_light->shadow_resolution() == 2048,
        "Legacy Scene did not receive DirectionalLight shadow defaults");
    std::error_code shadow_remove_error;
    std::filesystem::remove(shadow_scene_path, shadow_remove_error);

    GameObject& model_object = scene.create_game_object("Registry Model");
    model_object.add_component<ModelComponent>(
        AssetHandle{"model:stable"}, nullptr);
    const auto model_read = read_property(
        scene, model_object.id(), ComponentType::Model,
        ComponentPropertyId::ModelReference);
    const auto model_write = write_property(
        scene, model_object.id(), ComponentType::Model,
        ComponentPropertyId::ModelReference,
        ComponentPropertyValue{ComponentAssetUuid{
            ComponentAssetReferenceKind::Model, "model:new"}});
    passed &= require(
        model_read.success &&
        std::get<ComponentAssetUuid>(*model_read.value).uuid ==
            "model:stable" && !model_write.success &&
        model_write.error_code == ComponentPropertyAccessError::NotWritable &&
        model_object.component<ModelComponent>()->model_ref().uuid ==
            "model:stable",
        "ModelRef identity access bypassed resource lifecycle protection");

    GameObject& cube_object = scene.create_game_object("Cube");
    cube_object.add_component<MeshRendererComponent>();
    const auto* mesh_reference = find_property(
        ComponentType::MeshRenderer,
        ComponentPropertyId::MeshRendererMeshReference);
    const auto* material_reference = find_property(
        ComponentType::MeshRenderer,
        ComponentPropertyId::MeshRendererMaterialReference);
    const std::uint64_t generation_before_cube_rejection =
        scene.content_generation();
    const auto cube_write = write_property(
        scene, cube_object.id(), ComponentType::MeshRenderer,
        ComponentPropertyId::MeshRendererMeshReference,
        ComponentPropertyValue{ComponentAssetUuid{
            ComponentAssetReferenceKind::Mesh, "mesh:new"}});
    passed &= require(
        mesh_reference && material_reference &&
        mesh_reference->readable && !mesh_reference->writable &&
        material_reference->readable && !material_reference->writable &&
        !cube_write.success &&
        cube_write.error_code == ComponentPropertyAccessError::NotWritable &&
        scene.content_generation() == generation_before_cube_rejection,
        "Cube resource identities were treated as ordinary writable properties");

    const AssetReferenceSlot* material_slot = find_asset_reference_slot(
        ComponentType::MeshRenderer,
        ComponentPropertyId::MeshRendererMaterialReference, 0);
    const AssetReferenceSlot* mesh_slot = find_asset_reference_slot(
        ComponentType::MeshRenderer,
        ComponentPropertyId::MeshRendererMeshReference, 0);
    const AssetReferenceSlot* model_slot = find_asset_reference_slot(
        ComponentType::Model, ComponentPropertyId::ModelReference, 0);
    const AssetReferenceSlot* ui_texture_slot = find_asset_reference_slot(
        ComponentType::UIImage,
        ComponentPropertyId::UIImageTextureReference, 0);
    passed &= require(
        material_slot && mesh_slot && model_slot && ui_texture_slot &&
        ui_texture_slot->asset_type == AssetReferenceType::Texture &&
        find_asset_reference_slot(
            ComponentType::MeshRenderer,
            ComponentPropertyId::MeshRendererMaterialReference, 1) == nullptr,
        "Stable asset reference slots or SlotIndex validation are incorrect");

    sentwin::assets::AssetRegistry source_registry;
    sentwin::assets::AssetRegistry artifact_registry;
    sentwin::assets::AssetRegistryEntry material_entry;
    material_entry.handle.uuid = "uuid-material";
    material_entry.type = sentwin::assets::AssetType::Material;
    material_entry.relative_path = "materials/registered.mat";
    sentwin::assets::AssetRegistryEntry texture_entry;
    texture_entry.handle.uuid = "uuid-texture";
    texture_entry.type = sentwin::assets::AssetType::Texture;
    texture_entry.relative_path = "textures/registered.png";
    passed &= require(
        source_registry.apply_created(material_entry) ==
            sentwin::assets::AssetRegistrationResult::Added &&
        source_registry.apply_created(texture_entry) ==
            sentwin::assets::AssetRegistrationResult::Added &&
        validate_asset_reference(
            *material_slot, AssetReferenceValue{"uuid-material"},
            source_registry, artifact_registry).success &&
        !validate_asset_reference(
            *model_slot, AssetReferenceValue{"uuid-material"},
            source_registry, artifact_registry).success &&
        validate_asset_reference(
            *model_slot, AssetReferenceValue{}, source_registry,
            artifact_registry).success &&
        validate_asset_reference(
            *model_slot, AssetReferenceValue{"uuid-missing"},
            source_registry, artifact_registry).missing &&
        validate_asset_reference(
            *ui_texture_slot, AssetReferenceValue{"uuid-texture"},
            source_registry, artifact_registry).success &&
        !validate_asset_reference(
            *ui_texture_slot, AssetReferenceValue{"uuid-material"},
            source_registry, artifact_registry).success,
        "Asset reference UUID type, empty, or Missing validation failed");

    GameObject& reference_model = scene.create_game_object("Reference Model");
    reference_model.add_component<ModelComponent>(
        AssetHandle{"model:before"}, nullptr);
    const auto reference_write = write_asset_reference(
        scene, reference_model.id(), *model_slot,
        AssetReferenceValue{"model:after"});
    const auto reference_read = read_asset_reference(
        scene, reference_model.id(), *model_slot);
    ReferenceAdapter adapter;
    const auto notification = notify_asset_reference_changed(
        scene, reference_model.id(), *model_slot,
        AssetReferenceValue{"model:before"},
        AssetReferenceValue{"model:after"}, 42, adapter);
    passed &= require(
        reference_write.success && reference_write.changed &&
        reference_read.success &&
        reference_read.value->uuid == "model:after" &&
        reference_model.component<ModelComponent>()->runtime_instance() ==
            nullptr && notification.success && adapter.model_generation == 42 &&
        adapter.mesh_generation == 0 && adapter.material_generation == 0,
        "Persistent Model UUID write or typed runtime dispatch failed");

    const auto scene_path = std::filesystem::temp_directory_path() /
        "SenTwinComponentPropertyRegistryScene.scene";
    passed &= require(scene.save_to_file(scene_path),
                      "Property coverage Scene could not be saved");
    nlohmann::json saved_scene;
    if (std::ifstream input(scene_path); input.is_open()) input >> saved_scene;
    bool serialized_runtime_missing = false;
    for (const auto& saved_object : saved_scene.value(
             "game_objects", nlohmann::json::array())) {
        for (const auto& saved_component : saved_object.value(
                 "components", nlohmann::json::array())) {
            if (saved_component.value("type", "") == "Model" &&
                saved_component.contains("missing"))
                serialized_runtime_missing = true;
        }
    }
    passed &= require(
        !serialized_runtime_missing,
        "Transient Model missing state was serialized as a component property");
    std::error_code remove_error;
    std::filesystem::remove(scene_path, remove_error);

    const auto missing_component = read_property(
        scene, camera_id, ComponentType::MeshRenderer,
        ComponentPropertyId::MeshRendererMeshReference);
    passed &= require(
        !missing_component.success &&
        missing_component.error_code ==
            ComponentPropertyAccessError::ComponentMissing,
        "Missing component access was not rejected safely");

    using sentwin::editor::ComponentPropertyCommand;
    using sentwin::editor::EditorCommandClock;
    using sentwin::editor::EditorCommandContext;
    using sentwin::editor::EditorCommandError;
    using sentwin::editor::EditorCommandStack;
    PropertyResolver resolver(scene);
    EditorCommandContext context{
        "project", "scene", scene.lifetime_generation(), &resolver};
    EditorCommandStack stack;
    stack.set_scope("project", "scene");
    const auto command_time = EditorCommandClock::now();

    GameObject& rect_owner = scene.create_game_object("UI Rect Property Owner");
    rect_owner.add_component<TransformComponent>();
    passed &= require(scene.add_component(rect_owner.id(), ComponentType::UIRect).success(),
        "UI Rect could not be added through Scene API");
    EditorCommandStack rect_stack;
    rect_stack.set_scope("project", "scene");
    passed &= require(rect_stack.execute(std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(), rect_owner.id(),
            ComponentType::UIRect, ComponentPropertyId::UIRectAnchoredPosition,
            ComponentPropertyValue{glm::vec2(0.0f)},
            ComponentPropertyValue{glm::vec2(12.0f, -8.0f)},
            "ui-rect-position", command_time), context).success &&
        rect_stack.undo_count() == 1 &&
        rect_owner.component<UIRectComponent>()->data().anchored_position.x == 12.0f &&
        rect_stack.undo(context).success &&
        rect_owner.component<UIRectComponent>()->data().anchored_position.x == 0.0f &&
        rect_stack.redo(context).success &&
        rect_owner.component<UIRectComponent>()->data().anchored_position.y == -8.0f,
        "UI Rect property command did not execute/undo/redo");
    // UI Editor gestures use the same real Scene property/command transaction.
    {
        EditorCommandStack resize_stack; resize_stack.set_scope("project", "scene");
        sentwin::editor::EditorEditSession session;
        const auto d = rect_owner.component<UIRectComponent>()->data();
        const glm::vec2 pos(d.anchored_position.x,d.anchored_position.y), size(d.size_delta.x,d.size_delta.y);
        const auto make = [&](glm::vec2 p, glm::vec2 s) {
            return std::make_unique<sentwin::editor::UIRectResizeCommand>(context, rect_owner.id(), pos, size, p, s, "ui-resize");
        };
        const auto begin = [&] { return session.begin_edit({.project_uuid=context.project_id, .scene_id=context.scene_id,
            .scene_generation=context.scene_generation, .game_object_id=rect_owner.id(), .component_type=ComponentType::UIRect,
            .property_id=ComponentPropertyId::UIRectSizeDelta, .merge_key="ui-resize", .before_value=d}, make(pos,size), context).success; };
        passed &= require(begin() && session.preview_update({},make({25,12},{200,70}),context).success &&
            session.preview_update({},make({35,22},{240,80}),context).success && session.commit_edit(resize_stack,context).success &&
            resize_stack.undo_count()==1 && resize_stack.undo(context).success &&
            rect_owner.component<UIRectComponent>()->data().anchored_position == d.anchored_position &&
            rect_owner.component<UIRectComponent>()->data().size_delta == d.size_delta && resize_stack.redo(context).success &&
            rect_owner.component<UIRectComponent>()->data().size_delta == sentwin::runtime::ui::UiVec2{240,80},
            "Resize position and size did not commit/undo/redo as one gesture");
        passed &= require(resize_stack.undo(context).success && begin() &&
            session.preview_update({},make({25,12},{200,70}),context).success && session.cancel_edit(context).success &&
            rect_owner.component<UIRectComponent>()->data().size_delta == d.size_delta &&
            rect_owner.component<UIRectComponent>()->data().anchored_position == d.anchored_position,
            "Resize cancel failed to restore both properties");
        passed &= require(begin() && session.preview_update({},make(pos,size+glm::vec2(10,0)),context).success &&
            session.commit_edit(resize_stack,context).success && resize_stack.undo_count()==1 &&
            resize_stack.undo(context).success && rect_owner.component<UIRectComponent>()->data().size_delta == d.size_delta,
            "Size-only resize was lost when Anchored Position stayed fixed");
        passed &= require(begin() && session.commit_edit(resize_stack,context).success && resize_stack.undo_count()==0,
            "No-motion resize created history");
        auto invalid = make({25,12},{NAN,70});
        passed &= require(!invalid->execute(context).success &&
            rect_owner.component<UIRectComponent>()->data().anchored_position == d.anchored_position &&
            rect_owner.component<UIRectComponent>()->data().size_delta == d.size_delta,
            "Failed resize left half-applied property state");
    }
    {
    EditorCommandStack drag_stack; drag_stack.set_scope("project", "scene");
    {
        EditorCommandStack nudge_stack; nudge_stack.set_scope("project", "scene");
        const auto original = rect_owner.component<UIRectComponent>()->data().anchored_position;
        const auto time = sentwin::editor::EditorCommandClock::now();
        for (int i = 0; i < 20; ++i) {
            passed &= require(nudge_stack.execute(std::make_unique<ComponentPropertyCommand>(context.project_id, context.scene_id,
                context.scene_generation, rect_owner.id(), ComponentType::UIRect, ComponentPropertyId::UIRectAnchoredPosition,
                glm::vec2(original.x+i,original.y),glm::vec2(original.x+i+1,original.y), "ui-nudge:"+rect_owner.id().value(),
                time+std::chrono::milliseconds(i*100)), context).success, "Repeated nudge failed");
        }
        passed &= require(nudge_stack.undo_count()==1 && nudge_stack.undo(context).success &&
            rect_owner.component<UIRectComponent>()->data().anchored_position == original && nudge_stack.redo(context).success &&
            rect_owner.component<UIRectComponent>()->data().anchored_position.x == original.x+20,
            "Held keyboard repeat did not merge into one Undo/Redo");
        nudge_stack.break_merge_chain();
        passed &= require(nudge_stack.execute(std::make_unique<ComponentPropertyCommand>(context.project_id, context.scene_id,
            context.scene_generation,rect_owner.id(),ComponentType::UIRect,ComponentPropertyId::UIRectAnchoredPosition,
            glm::vec2(original.x+20,original.y),glm::vec2(original.x+21,original.y),"ui-nudge:"+rect_owner.id().value(),
            time+std::chrono::milliseconds(2000)),context).success && nudge_stack.undo_count()==2,
            "Released keyboard gesture merged with next gesture");
        passed &= require(nudge_stack.undo(context).success && nudge_stack.undo(context).success,
            "Nudge fixture restore failed");
    }
    sentwin::editor::EditorEditSession drag_session;
    {
        EditorCommandStack rotations;
        rotations.set_scope(context.project_id, context.scene_id);
        passed &= require(rotations.execute(std::make_unique<ComponentPropertyCommand>(context.project_id,context.scene_id,
            context.scene_generation,rect_owner.id(),ComponentType::UIRect,ComponentPropertyId::UIRectRotation,
            0.f,90.f,"ui-rotation"),context).success && rect_owner.component<UIRectComponent>()->data().rotation_degrees==90.f,
            "UI Rotation property command failed");
        passed &= require(rotations.undo(context).success && rect_owner.component<UIRectComponent>()->data().rotation_degrees==0.f &&
            rotations.redo(context).success && rect_owner.component<UIRectComponent>()->data().rotation_degrees==90.f &&
            rotations.undo(context).success,"UI Rotation Undo/Redo failed");
    }
    const auto drag_before = ComponentPropertyValue{glm::vec2(12, -8)};
    const auto drag_after = ComponentPropertyValue{glm::vec2(52, 22)};
    const auto drag_key = "ui-rect-drag:" + rect_owner.id().value();
    const auto drag_command = [&](const ComponentPropertyValue& after) {
        return std::make_unique<ComponentPropertyCommand>(context.project_id, context.scene_id,
            context.scene_generation, rect_owner.id(), ComponentType::UIRect,
            ComponentPropertyId::UIRectAnchoredPosition, drag_before, after, drag_key);
    };
    const auto begin_drag = [&] {
        return drag_session.begin_edit({.project_uuid = context.project_id, .scene_id = context.scene_id,
            .scene_generation = context.scene_generation, .game_object_id = rect_owner.id(),
            .component_type = ComponentType::UIRect, .property_id = ComponentPropertyId::UIRectAnchoredPosition,
            .merge_key = drag_key, .source = sentwin::editor::EditorEditSource::Other, .before_value = drag_before},
            drag_command(drag_before), context).success;
    };
    passed &= require(begin_drag() &&
        drag_session.preview_update(ComponentPropertyValue{glm::vec2(32, 12)},
            drag_command(ComponentPropertyValue{glm::vec2(32, 12)}), context).success &&
        drag_session.preview_update(drag_after, drag_command(drag_after), context).success &&
        drag_stack.undo_count() == 0 && drag_session.commit_edit(drag_stack, context).success &&
        drag_stack.undo_count() == 1 && drag_stack.undo(context).success &&
        rect_owner.component<UIRectComponent>()->data().anchored_position == sentwin::runtime::ui::UiVec2{12, -8} &&
        drag_stack.redo(context).success &&
        rect_owner.component<UIRectComponent>()->data().anchored_position == sentwin::runtime::ui::UiVec2{52, 22},
        "UI drag must preview then commit exactly one undoable property command");
    passed &= require(drag_stack.undo(context).success && begin_drag() &&
        drag_session.preview_update(drag_after, drag_command(drag_after), context).success &&
        drag_session.cancel_edit(context).success &&
        rect_owner.component<UIRectComponent>()->data().anchored_position == sentwin::runtime::ui::UiVec2{12, -8} &&
        drag_stack.undo_count() == 0, "Escape/focus cancellation must restore Before without history");
    passed &= require(begin_drag() && drag_session.commit_edit(drag_stack, context).success &&
        drag_stack.undo_count() == 0, "No-motion drag added history");
    passed &= require(begin_drag() &&
        drag_session.preview_update(drag_after, drag_command(drag_after), context).success &&
        drag_session.preview_update(drag_before, drag_command(drag_before), context).success &&
        drag_session.commit_edit(drag_stack, context).success && drag_stack.undo_count() == 0,
        "Drag returning to Before added history");
    passed &= require(begin_drag(), "Cannot begin scoped drag");
    auto next_scope = context; next_scope.scene_id = "next-scene"; ++next_scope.scene_generation;
    passed &= require(drag_session.cancel_edit(next_scope).success && !drag_session.active() &&
        rect_owner.component<UIRectComponent>()->data().anchored_position == sentwin::runtime::ui::UiVec2{12, -8},
        "Expired drag accessed new Scene scope");
    const auto deleted_id = scene.create_game_object("Deleted drag target").id();
    scene.game_object(deleted_id)->add_component<TransformComponent>();
    passed &= require(scene.add_component(deleted_id, ComponentType::UIRect).success(), "Missing deletion fixture Rect");
    const auto deletion_command = [&](glm::vec2 after) {
        return std::make_unique<ComponentPropertyCommand>(context.project_id, context.scene_id,
            context.scene_generation, deleted_id, ComponentType::UIRect, ComponentPropertyId::UIRectAnchoredPosition,
            ComponentPropertyValue{glm::vec2(0)}, ComponentPropertyValue{after}, "deleted-ui-drag");
    };
    passed &= require(drag_session.begin_edit({.project_uuid = context.project_id, .scene_id = context.scene_id,
        .scene_generation = context.scene_generation, .game_object_id = deleted_id,
        .component_type = ComponentType::UIRect, .property_id = ComponentPropertyId::UIRectAnchoredPosition,
        .merge_key = "deleted-ui-drag", .before_value = ComponentPropertyValue{glm::vec2(0)}},
        deletion_command(glm::vec2(0)), context).success &&
        drag_session.preview_update(ComponentPropertyValue{glm::vec2(10)}, deletion_command(glm::vec2(10)), context).success &&
        scene.remove_game_object(deleted_id), "Deletion during drag fixture failed");
    (void)drag_session.cancel_edit(context);
    passed &= require(!drag_session.active() && !scene.game_object(deleted_id) && drag_stack.undo_count() == 0,
        "Deleted drag target retained a transaction or history");
    }
    passed &= require(!validate_property_value(scene, rect_owner.id(),
            ComponentType::UIRect, ComponentPropertyId::UIRectAnchorMin,
            ComponentPropertyValue{glm::vec2(2.0f, 0.0f)}).success &&
        !validate_property_value(scene, rect_owner.id(),
            ComponentType::UIRect, ComponentPropertyId::UIRectMinimumSize,
            ComponentPropertyValue{glm::vec2(-1.0f, 0.0f)}).success,
        "UI Rect invalid anchors or minimum size were accepted");
    passed &= require(scene.add_component(rect_owner.id(), ComponentType::UIImage).success(),
        "UI Image could not be added to a Rect through Scene API");
    EditorCommandStack image_stack;
    image_stack.set_scope("project", "scene");
    passed &= require(image_stack.execute(std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(), rect_owner.id(),
            ComponentType::UIImage, ComponentPropertyId::UIImageColor,
            ComponentPropertyValue{glm::vec4(1.0f)},
            ComponentPropertyValue{glm::vec4(0.2f, 0.4f, 0.6f, 0.8f)},
            "ui-image-color", command_time), context).success &&
        rect_owner.component<UIImageComponent>()->data().color.r == 0.2f &&
        image_stack.undo(context).success &&
        rect_owner.component<UIImageComponent>()->data().color.r == 1.0f &&
        image_stack.redo(context).success &&
        rect_owner.component<UIImageComponent>()->data().color.a == 0.8f,
        "UI Image Color command did not execute/undo/redo");
    EditorCommandStack image_texture_stack;
    image_texture_stack.set_scope("project", "scene");
    passed &= require(image_texture_stack.execute(
            std::make_unique<ComponentPropertyCommand>(
                "project", "scene", scene.lifetime_generation(),
                rect_owner.id(), ComponentType::UIImage,
                ComponentPropertyId::UIImageTextureReference,
                ComponentPropertyValue{ComponentAssetUuid{
                    ComponentAssetReferenceKind::Texture, {}}},
                ComponentPropertyValue{ComponentAssetUuid{
                    ComponentAssetReferenceKind::Texture,
                    "texture:missing-ui"}},
                "ui-image-texture", command_time), context).success &&
        rect_owner.component<UIImageComponent>()->data().texture_ref.uuid ==
            "texture:missing-ui" &&
        image_texture_stack.undo(context).success &&
        rect_owner.component<UIImageComponent>()->data().texture_ref.uuid.empty() &&
        image_texture_stack.redo(context).success &&
        rect_owner.component<UIImageComponent>()->data().texture_ref.uuid ==
            "texture:missing-ui",
        "UI Image Texture UUID command did not execute/undo/redo");
    passed &= require(!validate_property_value(scene, rect_owner.id(),
            ComponentType::UIImage, ComponentPropertyId::UIImageOpacity,
            ComponentPropertyValue{2.0f}).success &&
        !validate_property_value(scene, rect_owner.id(),
            ComponentType::UIImage, ComponentPropertyId::UIImageColor,
            ComponentPropertyValue{glm::vec4(-1.0f)}).success,
        "UI Image invalid opacity or color was accepted");
    passed &= require(scene.add_component(rect_owner.id(), ComponentType::UIButton).success(),
        "UI Button could not be added to Rect + Image");
    EditorCommandStack button_stack;
    button_stack.set_scope("project", "scene");
    passed &= require(button_stack.execute(std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(), rect_owner.id(),
            ComponentType::UIButton, ComponentPropertyId::UIButtonPressedColor,
            ComponentPropertyValue{glm::vec4(0.78f, 0.78f, 0.78f, 1.0f)},
            ComponentPropertyValue{glm::vec4(0.2f, 0.3f, 0.4f, 1.0f)},
            "ui-button-pressed", command_time), context).success &&
        rect_owner.component<UIButtonComponent>()->data().state_colors[2].r == 0.2f &&
        button_stack.undo(context).success &&
        rect_owner.component<UIButtonComponent>()->data().state_colors[2].r == 0.78f &&
        button_stack.redo(context).success &&
        rect_owner.component<UIButtonComponent>()->data().state_colors[2].b == 0.4f,
        "UI Button property command did not execute/undo/redo");
    passed &= require(!validate_property_value(scene, rect_owner.id(),
            ComponentType::UIButton, ComponentPropertyId::UIButtonDisabledColor,
            ComponentPropertyValue{glm::vec4(-1.0f)}).success,
        "Invalid UI Button color was accepted");
    passed &= require(scene.add_component(rect_owner.id(), ComponentType::UIText).success(),
        "UI Text could not be added to a Rect");
    EditorCommandStack text_stack;
    text_stack.set_scope("project", "scene");
    const std::string chinese_text = "\xE4\xB8\xAD\xE6\x96\x87 Text\nNext";
    passed &= require(text_stack.execute(std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(), rect_owner.id(),
            ComponentType::UIText, ComponentPropertyId::UITextContent,
            ComponentPropertyValue{std::string{}},
            ComponentPropertyValue{chinese_text},
            "ui-text-content", command_time), context).success &&
        rect_owner.component<UITextComponent>()->data().utf8_text == chinese_text &&
        text_stack.undo(context).success &&
        rect_owner.component<UITextComponent>()->data().utf8_text.empty() &&
        text_stack.redo(context).success &&
        rect_owner.component<UITextComponent>()->data().utf8_text == chinese_text,
        "UI Text content command did not execute/undo/redo");
    passed &= require(!validate_property_value(scene, rect_owner.id(),
            ComponentType::UIText, ComponentPropertyId::UITextFontSize,
            ComponentPropertyValue{0.0f}).success,
        "UI Text invalid font size was accepted");

    GameObject& canvas_owner = scene.create_game_object("UI Canvas Property Owner");
    canvas_owner.add_component<TransformComponent>();
    passed &= require(scene.add_component(canvas_owner.id(), ComponentType::UICanvas).success(),
        "UI Canvas could not be added through Scene API");
    EditorCommandStack canvas_stack;
    canvas_stack.set_scope("project", "scene");
    passed &= require(canvas_stack.execute(std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(), canvas_owner.id(),
            ComponentType::UICanvas, ComponentPropertyId::UICanvasReferenceResolution,
            ComponentPropertyValue{glm::vec2(1920.0f, 1080.0f)},
            ComponentPropertyValue{glm::vec2(1280.0f, 720.0f)},
            "ui-canvas-resolution", command_time), context).success &&
        canvas_owner.component<UICanvasComponent>()->data().reference_resolution.x == 1280.0f &&
        canvas_stack.undo(context).success &&
        canvas_owner.component<UICanvasComponent>()->data().reference_resolution.x == 1920.0f &&
        canvas_stack.redo(context).success &&
        canvas_owner.component<UICanvasComponent>()->data().reference_resolution.y == 720.0f,
        "UI Canvas property command did not execute/undo/redo");
    passed &= require(!validate_property_value(scene, canvas_owner.id(),
            ComponentType::UICanvas, ComponentPropertyId::UICanvasScaleMode,
            ComponentPropertyValue{ComponentPropertyEnumValue{
                ComponentPropertyEnumType::UICanvasScaleMode, 9}}).success &&
        !validate_property_value(scene, canvas_owner.id(),
            ComponentType::UICanvas, ComponentPropertyId::UICanvasReferenceResolution,
            ComponentPropertyValue{glm::vec2(0.0f, 720.0f)}).success &&
        !validate_property_value(scene, canvas_owner.id(),
            ComponentType::UICanvas, ComponentPropertyId::UICanvasMatchWidthOrHeight,
            ComponentPropertyValue{1.5f}).success,
        "UI Canvas accepted invalid mode, resolution, or match value");

    const auto manifest_path = std::filesystem::temp_directory_path() /
        "SenTwinScriptInspectorManifest.json";
    {
        nlohmann::json player = {
            {"typeId", "game.Player"}, {"typeName", "Game.Player"},
            {"sourceAssetUuids", nlohmann::json::array({"script-player"})}};
        player["properties"] = nlohmann::json::array();
        player["properties"].push_back({
            {"propertyId", "speed-id"}, {"name", "Speed"},
            {"displayName", "Speed"}, {"type", "float"},
            {"defaultValue", 2.5f}, {"tooltip", "Movement speed"}});
        player["properties"].push_back({
            {"propertyId", "tint-id"}, {"name", "Tint"},
            {"displayName", "Tint"}, {"type", "Color"},
            {"defaultValue", {{"r", 1.0f}, {"g", 0.5f},
                {"b", 0.25f}, {"a", 1.0f}}}});
        nlohmann::json enemy = {
            {"typeId", "game.Enemy"}, {"typeName", "Game.Enemy"},
            {"sourceAssetUuids", nlohmann::json::array({"script-enemy"})},
            {"properties", nlohmann::json::array()}};
        nlohmann::json manifest;
        manifest["types"] = nlohmann::json::array({player, enemy});
        std::ofstream output(manifest_path);
        output << manifest.dump(2);
    }
    sentwin::editor::ScriptInspectorManifest inspector_manifest;
    std::string manifest_error;
    sentwin::assets::AssetRegistry script_registry;
    sentwin::assets::AssetRegistryEntry player_source;
    player_source.handle.uuid = "script-player";
    player_source.type = sentwin::assets::AssetType::CSharpScript;
    player_source.relative_path = std::filesystem::path(u8"脚本/Player.cs");
    script_registry.apply_created(player_source);
    passed &= require(inspector_manifest.load(manifest_path, &manifest_error) &&
        inspector_manifest.available_types(script_registry).size() == 1,
        "Script selector exposed unavailable or missing script types");
    const auto* player_type = inspector_manifest.find(
        "script-player", "game.Player");
    bool script_ambiguous = true;
    passed &= require(inspector_manifest.unique_source_type("script-player", script_registry, &script_ambiguous) == player_type &&
        !script_ambiguous && inspector_manifest.unique_source_type("other-project", script_registry) == nullptr,
        "Script drop did not resolve the current project's stable source identity");
    auto renamed_script_source = player_source;
    renamed_script_source.relative_path = "Scripts/RenamedFile.cs";
    passed &= require(script_registry.apply_moved(renamed_script_source) == sentwin::assets::AssetRegistrationResult::Updated,
        "Script source rename failed");
    passed &= require(inspector_manifest.unique_source_type("script-player", script_registry) == player_type,
        "Script file rename broke stable type identity");
    script_registry.mark_missing("script-player");
    passed &= require(inspector_manifest.unique_source_type("script-player", script_registry) == nullptr,
        "Missing Script was offered as an attachable type");
    script_registry.apply_moved(player_source);
    sentwin::scene::ScriptSnapshot missing_script{
        "missing-script", "game.Missing", true,
        {{"orphan-id", std::string("preserve me")}}};
    auto bound_script = player_type
        ? sentwin::editor::bind_script_type(
              missing_script, *player_type, "script-player")
        : missing_script;
    sentwin::assets::AssetRegistryEntry enemy_source;
    enemy_source.handle.uuid = "script-enemy";
    enemy_source.type = sentwin::assets::AssetType::CSharpScript;
    enemy_source.relative_path = "Scripts/Enemy.cs";
    script_registry.apply_created(enemy_source);
    const auto* enemy_type = inspector_manifest.find(
        "script-enemy", "game.Enemy");
    const auto replaced_script = enemy_type
        ? sentwin::editor::bind_script_type(
              bound_script, *enemy_type, "script-enemy")
        : bound_script;
    auto cleared_script = sentwin::editor::clear_script_binding(bound_script);
    passed &= require(player_type &&
        bound_script.script_asset_uuid == "script-player" &&
        bound_script.script_type_id == "game.Player" &&
        bound_script.serialized_properties.size() == 3 &&
        enemy_type && replaced_script.script_asset_uuid == "script-enemy" &&
        replaced_script.script_type_id == "game.Enemy" &&
        replaced_script.serialized_properties.size() == 3 &&
        inspector_manifest.available_types(script_registry).size() == 2 &&
        cleared_script.script_asset_uuid.empty() &&
        cleared_script.script_type_id.empty() &&
        cleared_script.serialized_properties.size() == 3,
        "Script binding, replacement, clear, or Missing data preservation failed");

    {
        nlohmann::json ambiguous_manifest;
        std::ifstream input(manifest_path);
        input >> ambiguous_manifest;
        input.close();
        ambiguous_manifest["types"][1]["sourceAssetUuids"] = nlohmann::json::array({"script-player"});
        std::ofstream output(manifest_path);
        output << ambiguous_manifest.dump();
        output.close();
        sentwin::editor::ScriptInspectorManifest ambiguous_types;
        passed &= require(ambiguous_types.load(manifest_path, &manifest_error) &&
            ambiguous_types.unique_source_type("script-player", script_registry, &script_ambiguous) == nullptr && script_ambiguous,
            "Multi-behaviour source was silently attached to an arbitrary type");
    }

    GameObject& script_object = scene.create_game_object("Script Inspector");
    script_object.add_component<sentwin::scene::ScriptComponent>(
        missing_script.script_asset_uuid, missing_script.script_type_id,
        missing_script.enabled, missing_script.serialized_properties);
    EditorCommandStack script_stack;
    script_stack.set_scope("project", "scene");
    passed &= require(
        script_stack.execute(std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(),
            script_object.id(), "binding", missing_script, bound_script,
            "script-binding"), context).success &&
        script_object.component<sentwin::scene::ScriptComponent>()
                ->script_asset_uuid() == "script-player" &&
        script_stack.undo(context).success &&
        script_object.component<sentwin::scene::ScriptComponent>()
                ->script_asset_uuid() == "missing-script" &&
        script_object.component<sentwin::scene::ScriptComponent>()
                ->serialized_properties().size() == 1 &&
        script_stack.redo(context).success &&
        script_object.component<sentwin::scene::ScriptComponent>()
                ->script_type_id() == "game.Player",
        "Script binding command Undo/Redo did not restore the full snapshot");
    passed &= require(
        script_stack.execute(std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(),
            script_object.id(), "clear", bound_script, cleared_script,
            "script-clear"), context).success &&
        script_object.component<sentwin::scene::ScriptComponent>()
                ->script_asset_uuid().empty() &&
        script_object.component<sentwin::scene::ScriptComponent>()
                ->serialized_properties().size() == 3 &&
        script_stack.undo(context).success &&
        script_object.component<sentwin::scene::ScriptComponent>()
                ->script_asset_uuid() == "script-player",
        "Clearing and undoing a Script binding lost identity or properties");

    auto dragged_once = bound_script;
    auto dragged_final = bound_script;
    std::get<float>(dragged_once.serialized_properties[1].value) = 4.0f;
    std::get<float>(dragged_final.serialized_properties[1].value) = 7.0f;
    sentwin::editor::EditorTransaction script_drag;
    EditorCommandStack script_drag_stack;
    script_drag_stack.set_scope("project", "scene");
    passed &= require(
        script_drag.begin(std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(),
            script_object.id(), "speed-id", bound_script, bound_script,
            "script-speed-drag"), context).success &&
        script_drag.update(std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(),
            script_object.id(), "speed-id", bound_script, dragged_once,
            "script-speed-drag"), context).success &&
        script_drag.update(std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(),
            script_object.id(), "speed-id", bound_script, dragged_final,
            "script-speed-drag"), context).success &&
        script_drag.commit(script_drag_stack, context).success &&
        script_drag_stack.undo_count() == 1 &&
        script_drag_stack.undo(context).success,
        "Continuous Script value drag did not create exactly one command");

    const auto script_scene_path = std::filesystem::temp_directory_path() /
        "SenTwinScriptInspectorSaveLoad.scene";
    passed &= require(scene.save_to_file(script_scene_path),
        "Script Inspector Scene could not be saved");
    Scene reopened_script_scene;
    passed &= require(reopened_script_scene.load_from_file(script_scene_path),
        "Script Inspector Scene could not be loaded");
    const auto* reopened_script_object = reopened_script_scene.game_object(
        script_object.id());
    const auto* reopened_script = reopened_script_object
        ? reopened_script_object->component<sentwin::scene::ScriptComponent>()
        : nullptr;
    passed &= require(reopened_script &&
        reopened_script->script_asset_uuid() == "script-player" &&
        reopened_script->script_type_id() == "game.Player" &&
        reopened_script->serialized_properties().size() == 3 &&
        std::holds_alternative<glm::vec4>(
            reopened_script->serialized_properties()[2].value),
        "Script binding or Quaternion/Color data did not survive save/load");
    std::error_code script_test_remove_error;
    std::filesystem::remove(manifest_path, script_test_remove_error);
    std::filesystem::remove(script_scene_path, script_test_remove_error);

    passed &= require(
        stack.execute(std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(), camera_id,
            ComponentType::Camera,
            ComponentPropertyId::CameraFieldOfViewDegrees,
            ComponentPropertyValue{72.0f}, ComponentPropertyValue{80.0f},
            "camera-fov", command_time), context).success &&
        stack.undo_count() == 1 &&
        camera_object.component<CameraComponent>()->field_of_view_degrees() ==
            80.0f && stack.undo(context).success &&
        camera_object.component<CameraComponent>()->field_of_view_degrees() ==
            72.0f && stack.redo(context).success &&
        camera_object.component<CameraComponent>()->field_of_view_degrees() ==
            80.0f,
        "Component property execute/undo/redo did not share Registry writes");

    EditorCommandStack shadow_stack;
    shadow_stack.set_scope("project", "scene");
    passed &= require(
        shadow_stack.execute(std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(), light_object.id(),
            ComponentType::DirectionalLight,
            ComponentPropertyId::DirectionalLightShadowStrength,
            ComponentPropertyValue{1.0f}, ComponentPropertyValue{0.35f},
            "light-shadow-strength", command_time), context).success &&
        light_object.component<DirectionalLightComponent>()->shadow_strength() == 0.35f &&
        shadow_stack.undo(context).success &&
        light_object.component<DirectionalLightComponent>()->shadow_strength() == 1.0f &&
        shadow_stack.redo(context).success &&
        light_object.component<DirectionalLightComponent>()->shadow_strength() == 0.35f,
        "Directional shadow property Undo/Redo did not use Registry writes");

    GameObject& collider_owner = scene.create_game_object("Physics Property Owner");
    collider_owner.add_component<TransformComponent>();
    passed &= require(scene.add_component(collider_owner.id(),
            ComponentType::BoxCollider).success(),
        "Box Collider could not be added for property Undo/Redo");
    EditorCommandStack collider_stack;
    collider_stack.set_scope("project", "scene");
    passed &= require(collider_stack.execute(
            std::make_unique<ComponentPropertyCommand>(
                "project", "scene", scene.lifetime_generation(),
                collider_owner.id(), ComponentType::BoxCollider,
                ComponentPropertyId::BoxColliderSize,
                ComponentPropertyValue{glm::vec3(1.0f)},
                ComponentPropertyValue{glm::vec3(2.0f, 3.0f, 4.0f)},
                "box-size", command_time), context).success &&
            collider_owner.component<BoxColliderComponent>()->size() ==
                glm::vec3(2.0f, 3.0f, 4.0f) &&
            collider_stack.undo(context).success &&
            collider_owner.component<BoxColliderComponent>()->size() ==
                glm::vec3(1.0f) && collider_stack.redo(context).success &&
            collider_owner.component<BoxColliderComponent>()->size() ==
                glm::vec3(2.0f, 3.0f, 4.0f),
        "Collider size property did not execute/undo/redo through Registry");
    passed &= require(!validate_property_value(scene, collider_owner.id(),
            ComponentType::BoxCollider, ComponentPropertyId::BoxColliderSize,
            ComponentPropertyValue{glm::vec3(0.0f)}).success &&
            !validate_property_value(scene, collider_owner.id(),
            ComponentType::BoxCollider, ComponentPropertyId::BoxColliderFriction,
            ComponentPropertyValue{1.1f}).success &&
            !validate_property_value(scene, collider_owner.id(),
            ComponentType::BoxCollider, ComponentPropertyId::BoxColliderLayer,
            ComponentPropertyValue{std::uint32_t{32}}).success,
        "Collider Registry accepted zero size or out-of-range Layer");

    passed &= require(scene.add_component(collider_owner.id(),
            ComponentType::Rigidbody).success(),
        "Rigidbody could not be added for property Undo/Redo");
    EditorCommandStack rigidbody_stack;
    rigidbody_stack.set_scope("project", "scene");
    passed &= require(rigidbody_stack.execute(
            std::make_unique<ComponentPropertyCommand>(
                "project", "scene", scene.lifetime_generation(),
                collider_owner.id(), ComponentType::Rigidbody,
                ComponentPropertyId::RigidbodyMass,
                ComponentPropertyValue{1.0f}, ComponentPropertyValue{5.0f},
                "rigidbody-mass", command_time), context).success &&
            collider_owner.component<RigidbodyComponent>()->mass() == 5.0f &&
            rigidbody_stack.undo(context).success &&
            collider_owner.component<RigidbodyComponent>()->mass() == 1.0f &&
            rigidbody_stack.redo(context).success &&
            collider_owner.component<RigidbodyComponent>()->mass() == 5.0f,
        "Rigidbody Mass Undo/Redo did not use Registry");
    passed &= require(!validate_property_value(scene, collider_owner.id(),
            ComponentType::Rigidbody, ComponentPropertyId::RigidbodyMass,
            ComponentPropertyValue{0.0f}).success &&
            !validate_property_value(scene, collider_owner.id(),
            ComponentType::Rigidbody, ComponentPropertyId::RigidbodyMotionType,
            ComponentPropertyValue{ComponentPropertyEnumValue{
                ComponentPropertyEnumType::RigidbodyMotion, 3}}).success,
        "Invalid Rigidbody Mass or Motion Type was accepted");
    passed &= require(!validate_property_value(scene, collider_owner.id(),
            ComponentType::Rigidbody, ComponentPropertyId::RigidbodyMaxLinearVelocity,
            ComponentPropertyValue{0.0f}).success &&
        !validate_property_value(scene, collider_owner.id(),
            ComponentType::Rigidbody, ComponentPropertyId::RigidbodyIsSleeping,
            ComponentPropertyValue{true}).success &&
        write_property(scene, collider_owner.id(), ComponentType::Rigidbody,
            ComponentPropertyId::RigidbodyCollisionDetection,
            ComponentPropertyValue{ComponentPropertyEnumValue{
                ComponentPropertyEnumType::RigidbodyCollisionDetection, 1}}).success &&
        collider_owner.component<RigidbodyComponent>()->collision_detection() ==
            RigidbodyCollisionDetection::Continuous,
        "Rigidbody stability properties or read-only sleeping state are invalid");

    passed &= require(
        stack.execute(std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(), camera_id,
            ComponentType::Camera,
            ComponentPropertyId::CameraFieldOfViewDegrees,
            ComponentPropertyValue{80.0f}, ComponentPropertyValue{90.0f},
            "camera-fov", command_time + std::chrono::milliseconds(10)),
            context).success &&
        stack.undo_count() == 1 && stack.undo(context).success &&
        camera_object.component<CameraComponent>()->field_of_view_degrees() ==
            72.0f,
        "Matching property commands did not merge");

    sentwin::editor::EditorTransaction drag;
    EditorCommandStack drag_stack;
    drag_stack.set_scope("project", "scene");
    passed &= require(
        drag.begin(std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(), camera_id,
            ComponentType::Camera,
            ComponentPropertyId::CameraFieldOfViewDegrees,
            ComponentPropertyValue{72.0f}, ComponentPropertyValue{72.0f},
            "drag-fov"), context).success &&
        drag.update(std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(), camera_id,
            ComponentType::Camera,
            ComponentPropertyId::CameraFieldOfViewDegrees,
            ComponentPropertyValue{72.0f}, ComponentPropertyValue{76.0f},
            "drag-fov"), context).success &&
        drag.update(std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(), camera_id,
            ComponentType::Camera,
            ComponentPropertyId::CameraFieldOfViewDegrees,
            ComponentPropertyValue{72.0f}, ComponentPropertyValue{78.0f},
            "drag-fov"), context).success &&
        drag.commit(drag_stack, context).success &&
        drag_stack.undo_count() == 1 && drag_stack.undo(context).success &&
        camera_object.component<CameraComponent>()->field_of_view_degrees() ==
            72.0f,
        "Continuous property transaction did not create one undo step");

    const std::size_t history_before_no_change = stack.undo_count();
    const std::uint64_t generation_before_no_change =
        scene.content_generation();
    passed &= require(
        stack.execute(std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(), camera_id,
            ComponentType::Camera,
            ComponentPropertyId::CameraFieldOfViewDegrees,
            ComponentPropertyValue{72.0f}, ComponentPropertyValue{72.0f},
            "camera-fov"), context).success &&
        stack.undo_count() == history_before_no_change &&
        scene.content_generation() == generation_before_no_change,
        "NoChange property command entered history or changed revision");

    const auto rejected = [&](ComponentPropertyValue value) {
        const std::uint64_t generation = scene.content_generation();
        const auto result = stack.execute(
            std::make_unique<ComponentPropertyCommand>(
                "project", "scene", scene.lifetime_generation(), camera_id,
                ComponentType::Camera,
                ComponentPropertyId::CameraFieldOfViewDegrees,
                ComponentPropertyValue{72.0f}, std::move(value), "camera-fov"),
            context);
        return !result.success &&
            result.category == EditorCommandError::InvalidProperty &&
            scene.content_generation() == generation;
    };
    passed &= require(
        rejected(ComponentPropertyValue{std::int32_t{90}}) &&
        rejected(ComponentPropertyValue{180.0f}) &&
        rejected(ComponentPropertyValue{ComponentPropertyEnumValue{
            ComponentPropertyEnumType::Invalid, 1}}),
        "Invalid type, range, or typed enum changed Scene revision");

    const std::uint64_t generation_before_read_only =
        scene.content_generation();
    const auto read_only_command = stack.execute(
        std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(), model_object.id(),
            ComponentType::Model, ComponentPropertyId::ModelReference,
            ComponentPropertyValue{ComponentAssetUuid{
                ComponentAssetReferenceKind::Model, "model:stable"}},
            ComponentPropertyValue{ComponentAssetUuid{
                ComponentAssetReferenceKind::Model, "model:new"}}),
        context);
    passed &= require(
        !read_only_command.success &&
        read_only_command.category == EditorCommandError::InvalidProperty &&
        scene.content_generation() == generation_before_read_only,
        "Read-only resource property command was accepted");

    auto wrong_scope = std::make_unique<ComponentPropertyCommand>(
        "other-project", "scene", scene.lifetime_generation(), camera_id,
        ComponentType::Camera,
        ComponentPropertyId::CameraFieldOfViewDegrees,
        ComponentPropertyValue{72.0f}, ComponentPropertyValue{75.0f});
    passed &= require(
        !stack.execute(std::move(wrong_scope), context).success,
        "Project scope mismatch was accepted");

    GameObject& transient = scene.create_game_object("Transient Property");
    transient.add_component<MeshRendererComponent>();
    const GameObjectId transient_id = transient.id();
    scene.remove_game_object(transient_id);
    const std::uint64_t generation_after_delete = scene.content_generation();
    auto missing_target = stack.execute(
        std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(), transient_id,
            ComponentType::Camera,
            ComponentPropertyId::CameraFieldOfViewDegrees,
            ComponentPropertyValue{45.0f}, ComponentPropertyValue{60.0f}),
        context);
    passed &= require(
        !missing_target.success &&
        missing_target.category == EditorCommandError::TargetMissing &&
        scene.content_generation() == generation_after_delete,
        "Deleted property target was not rejected safely");

    GameObject& componentless = scene.create_game_object("No Camera");
    const std::uint64_t generation_before_missing_component =
        scene.content_generation();
    const auto missing_component_command = stack.execute(
        std::make_unique<ComponentPropertyCommand>(
            "project", "scene", scene.lifetime_generation(), componentless.id(),
            ComponentType::Camera,
            ComponentPropertyId::CameraFieldOfViewDegrees,
            ComponentPropertyValue{45.0f}, ComponentPropertyValue{60.0f}),
        context);
    passed &= require(
        !missing_component_command.success &&
        missing_component_command.category ==
            EditorCommandError::ComponentMissing &&
        scene.content_generation() == generation_before_missing_component,
        "Missing Component command changed Scene revision");

    // Material-reference commands operate on the one real persistent slot in
    // MeshRendererComponent. Model materials remain ModelAsset-owned.
    MaterialCommandResolver material_resolver(scene);
    sentwin::editor::EditorCommandContext material_context{
        "project", "scene", scene.lifetime_generation(), &material_resolver};
    sentwin::editor::EditorCommandStack material_history;
    material_history.set_scope("project", "scene");
    MaterialAsset red{};
    red.handle.uuid = "material:red";
    red.name = "Red";
    red.material.base_color = glm::vec4(1, 0, 0, 1);
    MaterialAsset blue{};
    blue.handle.uuid = "material:blue";
    blue.name = "Blue";
    blue.material.base_color = glm::vec4(0, 0, 1, 1);
    auto red_asset = scene.asset_manager().register_material_asset(red);
    auto blue_asset = scene.asset_manager().register_material_asset(blue);
    GameObject& material_a = scene.create_game_object("Material A");
    GameObject& material_b = scene.create_game_object("Material B");
    material_a.add_component<MeshRendererComponent>();
    material_b.add_component<MeshRendererComponent>();
    auto* renderer_a = material_a.component<MeshRendererComponent>();
    auto* renderer_b = material_b.component<MeshRendererComponent>();
    renderer_a->material_ref().handle.uuid = red.handle.uuid;
    renderer_b->material_ref().handle.uuid = red.handle.uuid;
    scene.resolve_material_reference_binding(material_a.id(), 0);
    scene.resolve_material_reference_binding(material_b.id(), 0);
    const auto* command_material_slot = find_asset_reference_slot(
        ComponentType::MeshRenderer,
        ComponentPropertyId::MeshRendererMaterialReference, 0);
    using sentwin::editor::SetMaterialReferenceCommand;
    passed &= require(red_asset && blue_asset && command_material_slot,
        "Material command fixtures could not be created");
    const std::uint64_t material_generation_before =
        scene.material_reference_request_generation(material_a.id());
    passed &= require(material_history.execute(
        std::make_unique<SetMaterialReferenceCommand>(
            "project", "scene", scene.lifetime_generation(), material_a.id(),
            *command_material_slot, AssetReferenceValue{red.handle.uuid},
            AssetReferenceValue{blue.handle.uuid}), material_context).success &&
        renderer_a->material_ref().handle.uuid == blue.handle.uuid &&
        renderer_a->material_ref().asset == blue_asset &&
            renderer_b->material_ref().handle.uuid == red.handle.uuid &&
            renderer_b->material_ref().asset == red_asset,
        "Replacing one shared Material reference affected another object");
    passed &= require(
        scene.material_reference_request_generation(material_a.id()) >
            material_generation_before,
        "Material reference change did not advance Request Generation");
    const std::uint64_t material_generation_after_execute =
        scene.material_reference_request_generation(material_a.id());
    passed &= require(material_history.undo(material_context).success &&
        renderer_a->material_ref().handle.uuid == red.handle.uuid &&
        renderer_a->material_ref().asset == red_asset &&
        material_history.redo(material_context).success &&
        renderer_a->material_ref().handle.uuid == blue.handle.uuid &&
        scene.material_reference_request_generation(material_a.id()) >
            material_generation_after_execute,
        "Material reference Undo/Redo did not restore UUID binding");
    passed &= require(material_history.execute(
        std::make_unique<SetMaterialReferenceCommand>(
            "project", "scene", scene.lifetime_generation(), material_a.id(),
            *command_material_slot, AssetReferenceValue{blue.handle.uuid},
            AssetReferenceValue{}), material_context).success &&
        renderer_a->material_ref().handle.uuid.empty() &&
        renderer_a->material_ref().asset ==
            scene.asset_manager().default_material_asset(),
        "Clearing Material reference did not preserve empty UUID semantics");
    passed &= require(material_history.execute(
        std::make_unique<SetMaterialReferenceCommand>(
            "project", "scene", scene.lifetime_generation(), material_a.id(),
            *command_material_slot, AssetReferenceValue{},
            AssetReferenceValue{"material:missing"}), material_context).success &&
        renderer_a->material_ref().handle.uuid == "material:missing" &&
        renderer_a->material_ref().asset ==
            scene.asset_manager().default_material_asset(),
        "Missing Material UUID was not retained with default fallback");
    const std::size_t history_before_same = material_history.undo_count();
    passed &= require(material_history.execute(
        std::make_unique<SetMaterialReferenceCommand>(
            "project", "scene", scene.lifetime_generation(), material_a.id(),
            *command_material_slot, AssetReferenceValue{"material:missing"},
            AssetReferenceValue{"material:missing"}), material_context).success &&
        material_history.undo_count() == history_before_same,
        "NoChange Material reference entered history");
    passed &= require(find_asset_reference_slot(
        ComponentType::MeshRenderer,
        ComponentPropertyId::MeshRendererMaterialReference, 1) == nullptr &&
        find_asset_reference_slot(ComponentType::Model,
            ComponentPropertyId::MeshRendererMaterialReference, 0) == nullptr,
        "Unsupported multi-slot or Model material reference was fabricated");
    const GameObjectId dead_material_id = material_b.id();
    scene.remove_game_object(dead_material_id);
    const auto dead_result = material_history.execute(
        std::make_unique<SetMaterialReferenceCommand>(
            "project", "scene", scene.lifetime_generation(), dead_material_id,
            *command_material_slot, AssetReferenceValue{red.handle.uuid},
            AssetReferenceValue{blue.handle.uuid}), material_context);
    passed &= require(!dead_result.success &&
        dead_result.category == EditorCommandError::TargetMissing,
        "Deleted Material reference target was not rejected safely");

    const auto* command_mesh_slot = find_asset_reference_slot(
        ComponentType::MeshRenderer,
        ComponentPropertyId::MeshRendererMeshReference, 0);
    MeshCommandResolver mesh_resolver(scene);
    sentwin::editor::EditorCommandContext mesh_context{
        "project", "scene", scene.lifetime_generation(), &mesh_resolver};
    sentwin::editor::EditorCommandStack mesh_history;
    mesh_history.set_scope("project", "scene");
    GameObject& mesh_a = scene.create_game_object("Mesh A");
    GameObject& mesh_b = scene.create_game_object("Mesh B");
    mesh_a.add_component<TransformComponent>();
    mesh_b.add_component<TransformComponent>();
    mesh_a.add_component<MeshRendererComponent>();
    mesh_b.add_component<MeshRendererComponent>();
    auto* mesh_renderer_a = mesh_a.component<MeshRendererComponent>();
    auto* mesh_renderer_b = mesh_b.component<MeshRendererComponent>();
    mesh_renderer_a->mesh().handle.uuid = "mesh:primitive:cube";
    mesh_renderer_b->mesh().handle.uuid = "mesh:primitive:cube";
    scene.resolve_mesh_reference_binding(mesh_a.id(), 0, 1);
    scene.resolve_mesh_reference_binding(mesh_b.id(), 0, 1);
    const auto shared_cube = mesh_renderer_a->mesh().asset;
    using sentwin::editor::SetMeshReferenceCommand;
    passed &= require(command_mesh_slot && shared_cube &&
        mesh_renderer_b->mesh().asset == shared_cube,
        "Built-in Cube Mesh was not shared through AssetManager");
    const GameObjectId mesh_a_id = mesh_a.id();
    const GameObjectId mesh_b_id = mesh_b.id();
    const std::string name_before = mesh_a.name();
    const Transform transform_before =
        mesh_a.component<TransformComponent>()->local_transform();
    passed &= require(mesh_history.execute(
        std::make_unique<SetMeshReferenceCommand>(
            "project", "scene", scene.lifetime_generation(), mesh_a_id,
            *command_mesh_slot, AssetReferenceValue{"mesh:primitive:cube"},
            AssetReferenceValue{"mesh:primitive:quad"}), mesh_context).success &&
        mesh_renderer_a->mesh().handle.uuid == "mesh:primitive:quad" &&
        mesh_renderer_b->mesh().asset == shared_cube &&
        mesh_a.id() == mesh_a_id && mesh_a.name() == name_before &&
        mesh_a.component<TransformComponent>()->local_transform().matrix() ==
            transform_before.matrix(),
        "Mesh switch changed identity/state or another shared Mesh user");
    const SceneMeshRenderData* quad_render = nullptr;
    for (const auto& entry : scene.extract_render_data().mesh_renderers)
        if (entry.game_object_id == mesh_a_id) quad_render = &entry;
    passed &= require(quad_render && quad_render->mesh_ready &&
        quad_render->local_bounds.valid() &&
        quad_render->local_bounds.min.z == 0.0f &&
        quad_render->local_bounds.max.z == 0.0f,
        "Quad Mesh did not update SceneRenderData bounds");
    passed &= require(mesh_history.undo(mesh_context).success &&
        mesh_renderer_a->mesh().handle.uuid == "mesh:primitive:cube" &&
        mesh_history.redo(mesh_context).success &&
        mesh_renderer_a->mesh().handle.uuid == "mesh:primitive:quad",
        "Mesh reference Undo/Redo failed");
    passed &= require(mesh_history.execute(
        std::make_unique<SetMeshReferenceCommand>(
            "project", "scene", scene.lifetime_generation(), mesh_a_id,
            *command_mesh_slot, AssetReferenceValue{"mesh:primitive:quad"},
            AssetReferenceValue{}), mesh_context).success &&
        mesh_renderer_a->mesh().handle.uuid.empty() &&
        !mesh_renderer_a->mesh().asset,
        "Cleared Mesh continued displaying the old Mesh");
    passed &= require(mesh_history.execute(
        std::make_unique<SetMeshReferenceCommand>(
            "project", "scene", scene.lifetime_generation(), mesh_a_id,
            *command_mesh_slot, AssetReferenceValue{},
            AssetReferenceValue{"mesh:missing"}), mesh_context).success &&
        mesh_renderer_a->mesh().handle.uuid == "mesh:missing" &&
        !mesh_renderer_a->mesh().asset,
        "Missing Mesh UUID was not retained in a safe state");
    const SceneMeshRenderData* missing_render = nullptr;
    for (const auto& entry : scene.extract_render_data().mesh_renderers)
        if (entry.game_object_id == mesh_a_id) missing_render = &entry;
    passed &= require(missing_render && !missing_render->mesh_ready &&
        !missing_render->world_bounds.valid(),
        "Missing Mesh remained pickable or retained stale bounds");
    const std::uint64_t current_request =
        scene.mesh_reference_request_generation(mesh_a_id);
    mesh_renderer_a->mesh().handle.uuid = "mesh:primitive:cube";
    passed &= require(!scene.resolve_mesh_reference_binding(
            mesh_a_id, 0, current_request) &&
        !mesh_renderer_a->mesh().asset,
        "Stale Mesh load result overwrote the current runtime binding");
    // Restore the persistent identity after directly simulating a stale result.
    mesh_renderer_a->mesh().handle.uuid = "mesh:missing";
    const std::size_t mesh_history_before = mesh_history.undo_count();
    passed &= require(mesh_history.execute(
        std::make_unique<SetMeshReferenceCommand>(
            "project", "scene", scene.lifetime_generation(), mesh_a_id,
            *command_mesh_slot, AssetReferenceValue{"mesh:missing"},
            AssetReferenceValue{"mesh:missing"}), mesh_context).success &&
        mesh_history.undo_count() == mesh_history_before,
        "NoChange Mesh reference entered history");
    scene.remove_game_object(mesh_b_id);
    const auto deleted_mesh_result = mesh_history.execute(
        std::make_unique<SetMeshReferenceCommand>(
            "project", "scene", scene.lifetime_generation(), mesh_b_id,
            *command_mesh_slot, AssetReferenceValue{"mesh:primitive:cube"},
            AssetReferenceValue{"mesh:primitive:quad"}), mesh_context);
    passed &= require(!deleted_mesh_result.success &&
        deleted_mesh_result.category == EditorCommandError::TargetMissing,
        "Deleted Mesh reference target was not rejected safely");

    const auto* command_model_slot = find_asset_reference_slot(
        ComponentType::Model, ComponentPropertyId::ModelReference, 0);
    ModelCommandResolver model_resolver(scene);
    sentwin::editor::EditorCommandContext model_context{
        "project", "scene", scene.lifetime_generation(), &model_resolver};
    sentwin::editor::EditorCommandStack model_history;
    model_history.set_scope("project", "scene");
    GameObject& switch_model = scene.create_game_object("Switch Model");
    switch_model.add_component<TransformComponent>();
    switch_model.add_component<ModelComponent>(AssetHandle{"model:a"}, nullptr);
    GameObject& shared_model = scene.create_game_object("Shared Model");
    shared_model.add_component<TransformComponent>();
    shared_model.add_component<ModelComponent>(AssetHandle{"model:a"}, nullptr);
    const GameObjectId switch_id = switch_model.id();
    const GameObjectId shared_id = shared_model.id();
    scene.queue_model_reference_runtime(switch_id);
    scene.queue_model_reference_runtime(shared_id);
    std::size_t detach_notifications = 0;
    scene.set_model_instance_deletion_observer(
        [&](bool before, Scene::ModelInstanceDeletionContext& context,
            double) {
            if (before && context.game_object_id == switch_id)
                ++detach_notifications;
        });
    using sentwin::editor::SetModelReferenceCommand;
    auto switch_command = std::make_unique<SetModelReferenceCommand>(
        "project", "scene", scene.lifetime_generation(), switch_id,
        *command_model_slot, AssetReferenceValue{"model:a"},
        AssetReferenceValue{"model:b"});
    SetModelReferenceCommand* switch_command_view = switch_command.get();
    const uint64_t generation_a = scene.model_runtime_generation(switch_id);
    passed &= require(command_model_slot && model_history.execute(
            std::move(switch_command), model_context).success &&
        switch_model.component<ModelComponent>()->model_ref().uuid == "model:b" &&
        shared_model.component<ModelComponent>()->model_ref().uuid == "model:a" &&
        scene.model_runtime_generation(switch_id) > generation_a &&
        switch_command_view->request_generation() ==
            scene.model_runtime_generation(switch_id) &&
        detach_notifications == 1,
        "Model switch did not detach/queue independently with a new Generation");
    const uint64_t generation_b = scene.model_runtime_generation(switch_id);
    passed &= require(model_history.undo(model_context).success &&
        switch_model.component<ModelComponent>()->model_ref().uuid == "model:a" &&
        scene.model_runtime_generation(switch_id) > generation_b,
        "Model reference Undo did not create a fresh A request");
    const uint64_t generation_undo = scene.model_runtime_generation(switch_id);
    passed &= require(model_history.redo(model_context).success &&
        switch_model.component<ModelComponent>()->model_ref().uuid == "model:b" &&
        scene.model_runtime_generation(switch_id) > generation_undo,
        "Model reference Redo did not create a fresh B request");
    const auto missing_b = std::find_if(
        scene.missing_model_instances().begin(),
        scene.missing_model_instances().end(), [&](const auto& missing) {
            return missing.game_object_id == switch_id &&
                missing.model_ref.uuid == "model:b";
        });
    passed &= require(missing_b != scene.missing_model_instances().end() &&
        switch_model.component<ModelComponent>()->runtime_instance() == nullptr,
        "Missing Model did not retain UUID without a fake runtime instance");
    Scene::PendingModelInstance stale{
        AssetHandle{"model:a"}, switch_model.name(), Transform{}, true,
        switch_id, {}, true, generation_a};
    scene.mark_model_missing(stale);
    passed &= require(
        switch_model.component<ModelComponent>()->model_ref().uuid == "model:b" &&
        std::none_of(scene.missing_model_instances().begin(),
            scene.missing_model_instances().end(), [&](const auto& missing) {
                return missing.game_object_id == switch_id &&
                    missing.model_ref.uuid == "model:a";
            }),
        "Stale Model result overwrote the current UUID/Generation");
    passed &= require(model_history.execute(
        std::make_unique<SetModelReferenceCommand>(
            "project", "scene", scene.lifetime_generation(), switch_id,
            *command_model_slot, AssetReferenceValue{"model:b"},
            AssetReferenceValue{}), model_context).success &&
        switch_model.component<ModelComponent>()->model_ref().uuid.empty() &&
        switch_model.component<ModelComponent>()->runtime_instance() == nullptr,
        "Clearing ModelRef left a runtime instance or stale UUID");
    const std::size_t model_history_before = model_history.undo_count();
    passed &= require(model_history.execute(
        std::make_unique<SetModelReferenceCommand>(
            "project", "scene", scene.lifetime_generation(), switch_id,
            *command_model_slot, AssetReferenceValue{}, AssetReferenceValue{}),
        model_context).success &&
        model_history.undo_count() == model_history_before,
        "NoChange Model reference entered history");
    scene.remove_game_object(shared_id);
    const auto deleted_model_result = model_history.execute(
        std::make_unique<SetModelReferenceCommand>(
            "project", "scene", scene.lifetime_generation(), shared_id,
            *command_model_slot, AssetReferenceValue{"model:a"},
            AssetReferenceValue{"model:b"}), model_context);
    passed &= require(!deleted_model_result.success,
        "Deleted Model reference target was not rejected");

    // Scene persistence stores reference identity only. Missing and cleared
    // references must survive a full close/reopen-equivalent load.
    GameObject& persisted_mesh = scene.create_game_object("Persisted Missing Mesh");
    persisted_mesh.add_component<TransformComponent>();
    persisted_mesh.add_component<MeshRendererComponent>();
    const GameObjectId persisted_mesh_id = persisted_mesh.id();
    auto* persisted_renderer =
        persisted_mesh.component<MeshRendererComponent>();
    persisted_renderer->mesh().handle.uuid = "mesh:persisted-missing";
    persisted_renderer->material_ref().handle.uuid =
        "material:persisted-missing";
    scene.resolve_mesh_reference_binding(persisted_mesh_id, 0, 1);
    scene.resolve_material_reference_binding(persisted_mesh_id, 0);

    GameObject& persisted_model = scene.create_game_object("Persisted Missing Model");
    persisted_model.add_component<TransformComponent>();
    persisted_model.add_component<ModelComponent>(
        AssetHandle{"model:persisted-missing"}, nullptr);
    const GameObjectId persisted_model_id = persisted_model.id();

    GameObject& cleared_model = scene.create_game_object("Persisted Cleared Model");
    cleared_model.add_component<TransformComponent>();
    cleared_model.add_component<ModelComponent>(AssetHandle{}, nullptr);
    const GameObjectId cleared_model_id = cleared_model.id();

    const auto reference_scene_path = std::filesystem::temp_directory_path() /
        "SenTwinAssetReferenceRoundTrip.scene";
    passed &= require(scene.save_to_file(reference_scene_path),
        "Asset reference Scene could not be saved");
    nlohmann::json reference_json;
    if (std::ifstream input(reference_scene_path); input.is_open())
        input >> reference_json;
    bool serialized_path = false;
    for (const auto& object_json : reference_json.value(
             "game_objects", nlohmann::json::array())) {
        for (const auto& component_json : object_json.value(
                 "components", nlohmann::json::array())) {
            serialized_path |= component_json.contains("path") ||
                component_json.contains("absolute_path") ||
                component_json.contains("asset_path");
        }
    }
    passed &= require(!serialized_path,
        "Scene serialized an Asset path instead of UUID identity");
    passed &= require(scene.load_from_file(reference_scene_path),
        "Asset reference Scene could not be reopened");
    const GameObject* reloaded_mesh = scene.game_object(persisted_mesh_id);
    const auto* reloaded_renderer = reloaded_mesh
        ? reloaded_mesh->component<MeshRendererComponent>() : nullptr;
    const GameObject* reloaded_model = scene.game_object(persisted_model_id);
    const auto* reloaded_model_component = reloaded_model
        ? reloaded_model->component<ModelComponent>() : nullptr;
    const GameObject* reloaded_cleared = scene.game_object(cleared_model_id);
    const auto* reloaded_cleared_component = reloaded_cleared
        ? reloaded_cleared->component<ModelComponent>() : nullptr;
    passed &= require(
        reloaded_renderer != nullptr &&
            reloaded_renderer->mesh().handle.uuid ==
                "mesh:persisted-missing" &&
            !reloaded_renderer->mesh().asset &&
            reloaded_renderer->material_ref().handle.uuid ==
                "material:persisted-missing" &&
            reloaded_renderer->material_ref().asset ==
                scene.asset_manager().default_material_asset(),
        "Missing Mesh/Material UUID did not survive Scene reopen safely");
    passed &= require(
        reloaded_model_component != nullptr &&
            reloaded_model_component->model_ref().uuid ==
                "model:persisted-missing" &&
            reloaded_model_component->runtime_instance() == nullptr &&
            reloaded_cleared_component != nullptr &&
            reloaded_cleared_component->model_ref().uuid.empty(),
        "Missing or cleared ModelRef did not survive Scene reopen");
    std::filesystem::remove(reference_scene_path, remove_error);

    scene.cleanup();
    Log::shutdown();
    return passed ? 0 : 1;
}
