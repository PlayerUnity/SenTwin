#include "../../src/core/Log.h"
#include "../../src/scene/CameraComponent.h"
#include "../../src/scene/BehaviorComponent.h"
#include "../../src/scene/MeshRendererComponent.h"
#include "../../src/scene/ModelComponent.h"
#include "../../src/scene/Scene.h"
#include "../../src/scene/ScriptComponent.h"
#include "../../src/scene/TransformComponent.h"
#include "../../src/scene/ColliderComponent.h"
#include "../../src/scene/GameObjectSubtreeSnapshot.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <type_traits>

namespace {
bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}
} // namespace

int main() {
    using namespace nexus::scene;
    bool passed = true;
    Log::init(std::filesystem::temp_directory_path() /
              "NexusSceneComponentMutationTestLogs");

    Scene scene;
    scene.create_empty_scene();
    static_assert(!std::is_pointer_v<SceneCameraRenderData>);
    static_assert(!std::is_pointer_v<SceneDirectionalLightRenderData>);
    const GameObjectId initial_camera_id =
        scene.game_camera().game_object_id;
    const GameObjectId initial_light_id =
        scene.directional_light().game_object_id;
    const auto initial_render_data = scene.extract_render_data();
    passed &= require(
        initial_render_data.camera.game_object_id == initial_camera_id &&
        initial_render_data.directional_light.game_object_id == initial_light_id,
        "Initial Camera/Light selection was not exported to SceneRenderData");

    const std::uint64_t camera_generation_before = scene.camera_generation();
    auto current_camera_removed = scene.remove_component(
        initial_camera_id, ComponentType::Camera);
    const auto camera_removed_render_data = scene.extract_render_data();
    passed &= require(current_camera_removed.success() &&
        !scene.game_camera().game_object_id.valid() &&
        !camera_removed_render_data.camera.game_object_id.valid() &&
        scene.camera_generation() > camera_generation_before &&
        camera_removed_render_data.camera_generation ==
            scene.camera_generation(),
        "Removing the current Camera left stale runtime/render data");
    auto current_camera_restored = scene.restore_component(
        initial_camera_id, *current_camera_removed.removed_snapshot);
    const auto camera_restored_render_data = scene.extract_render_data();
    passed &= require(current_camera_restored.success() &&
        scene.game_camera().game_object_id == initial_camera_id &&
        camera_restored_render_data.camera.game_object_id == initial_camera_id,
        "Undo-style Camera restore did not reselect and republish the Camera");
    auto current_camera_redone = scene.remove_component(
        initial_camera_id, ComponentType::Camera);
    passed &= require(current_camera_redone.success() &&
        !scene.extract_render_data().camera.game_object_id.valid(),
        "Redo-style Camera removal left the Camera published");
    passed &= require(scene.restore_component(
        initial_camera_id, *current_camera_redone.removed_snapshot).success(),
        "Camera could not be restored after a redo-style removal");

    const std::uint64_t lighting_generation_before =
        scene.lighting_generation();
    auto current_light_removed = scene.remove_component(
        initial_light_id, ComponentType::DirectionalLight);
    const auto light_removed_render_data = scene.extract_render_data();
    passed &= require(current_light_removed.success() &&
        !scene.directional_light().game_object_id.valid() &&
        !light_removed_render_data.directional_light.game_object_id.valid() &&
        !scene.directional_light().active &&
        scene.lighting_generation() > lighting_generation_before &&
        light_removed_render_data.lighting_generation ==
            scene.lighting_generation(),
        "Removing the DirectionalLight left stale runtime/render data");
    auto current_light_restored = scene.restore_component(
        initial_light_id, *current_light_removed.removed_snapshot);
    const auto light_restored_render_data = scene.extract_render_data();
    passed &= require(current_light_restored.success() &&
        scene.directional_light().game_object_id == initial_light_id &&
        light_restored_render_data.directional_light.game_object_id ==
            initial_light_id,
        "Undo-style DirectionalLight restore did not republish lighting data");
    auto current_light_redone = scene.remove_component(
        initial_light_id, ComponentType::DirectionalLight);
    passed &= require(current_light_redone.success() &&
        !scene.extract_render_data().directional_light.game_object_id.valid(),
        "Redo-style DirectionalLight removal left lighting data published");
    passed &= require(scene.restore_component(
        initial_light_id, *current_light_redone.removed_snapshot).success(),
        "DirectionalLight could not be restored after redo-style removal");

    GameObject& object = scene.create_game_object("Component Target");
    const GameObjectId id = object.id();
    object.add_component<TransformComponent>();

    auto added = scene.add_component(id, ComponentType::Camera);
    passed &= require(added.success() &&
        object.component<CameraComponent>() != nullptr,
        "Scene add_component did not add Camera");
    const std::size_t count_after_add = object.component_count();
    auto duplicate = scene.add_component(id, ComponentType::Camera);
    passed &= require(duplicate.status == SceneComponentMutationStatus::NoChange &&
        object.component_count() == count_after_add,
        "Duplicate component changed the GameObject");

    CameraComponent* camera = object.component<CameraComponent>();
    camera->set_field_of_view_degrees(72.0f);
    camera->set_near_plane(0.2f);
    camera->set_far_plane(900.0f);
    auto removed = scene.remove_component(id, ComponentType::Camera);
    passed &= require(removed.success() && removed.removed_snapshot &&
        object.component<CameraComponent>() == nullptr,
        "Scene remove_component did not remove Camera or return its snapshot");
    auto restored = scene.restore_component(id, *removed.removed_snapshot);
    camera = object.component<CameraComponent>();
    passed &= require(restored.success() && camera &&
        camera->field_of_view_degrees() == 72.0f &&
        camera->near_plane() == 0.2f && camera->far_plane() == 900.0f,
        "Scene restore_component did not restore Camera data");

    const std::size_t before_failure = object.component_count();
    ComponentSnapshot corrupt = DirectionalLightSnapshot{};
    std::get<DirectionalLightSnapshot>(corrupt).version =
        kComponentSnapshotVersion + 1;
    auto corrupt_result = scene.restore_component(id, corrupt);
    passed &= require(
        corrupt_result.status == SceneComponentMutationStatus::InvalidSnapshot &&
        object.component_count() == before_failure &&
        object.component<DirectionalLightComponent>() == nullptr,
        "Failed restore left a partially initialized component");

    auto transform_removal = scene.remove_component(
        id, ComponentType::Transform);
    passed &= require(
        transform_removal.status == SceneComponentMutationStatus::InvalidComponent &&
        object.component<TransformComponent>() != nullptr,
        "Transform removal was not rejected atomically");

    GameObject& cube_a = scene.create_primitive_object(PrimitiveMeshType::Cube);
    GameObject& cube_b = scene.create_primitive_object(PrimitiveMeshType::Cube);
    const GameObjectId cube_a_id = cube_a.id();
    const std::string shared_mesh_uuid =
        cube_a.component<MeshRendererComponent>()->mesh().handle.uuid;
    const std::string shared_material_uuid =
        cube_a.component<MeshRendererComponent>()->material_ref().asset->handle.uuid;
    const std::shared_ptr<MeshAsset> shared_mesh =
        cube_a.component<MeshRendererComponent>()->mesh().asset;
    passed &= require(
        cube_b.component<MeshRendererComponent>()->mesh().asset == shared_mesh &&
        scene.mesh_runtime_reference_count(shared_mesh_uuid) == 2 &&
        scene.material_runtime_reference_count(shared_material_uuid) == 2,
        "Shared Mesh/Material runtime references were not counted per owner");
    const std::uint64_t renderer_generation_before =
        scene.mesh_renderer_generation();
    auto cube_renderer_removed = scene.remove_component(
        cube_a_id, ComponentType::MeshRenderer);
    const auto& removed_render_data = scene.extract_render_data();
    const bool removed_from_render_data = std::ranges::none_of(
        removed_render_data.mesh_renderers, [&](const SceneMeshRenderData& data) {
            return data.game_object_id == cube_a_id;
        });
    passed &= require(cube_renderer_removed.success() &&
        removed_from_render_data &&
        scene.mesh_runtime_reference_count(shared_mesh_uuid) == 1 &&
        scene.material_runtime_reference_count(shared_material_uuid) == 1 &&
        scene.mesh_renderer_generation() > renderer_generation_before &&
        shared_mesh.use_count() > 1,
        "MeshRenderer removal did not invalidate render data or detach only its references");
    auto cube_renderer_restored = scene.restore_component(
        cube_a_id, *cube_renderer_removed.removed_snapshot);
    MeshRendererComponent* restored_cube_renderer =
        scene.game_object(cube_a_id)->component<MeshRendererComponent>();
    const auto& restored_render_data = scene.extract_render_data();
    const SceneMeshRenderData* restored_cube_render = nullptr;
    for (const auto& data : restored_render_data.mesh_renderers)
        if (data.game_object_id == cube_a_id) restored_cube_render = &data;
    passed &= require(cube_renderer_restored.success() &&
        restored_cube_renderer &&
        restored_cube_renderer->mesh().asset == shared_mesh &&
        restored_cube_renderer->mesh().handle.uuid == shared_mesh_uuid &&
        restored_cube_render && restored_cube_render->mesh_ready &&
        restored_cube_render->local_bounds.valid() &&
        restored_cube_render->world_bounds.valid() &&
        scene.mesh_runtime_reference_count(shared_mesh_uuid) == 2 &&
        scene.material_runtime_reference_count(shared_material_uuid) == 2,
        "MeshRenderer restore did not resolve UUIDs or rebuild Bounds/RenderData");

    GameObject& mesh_object = scene.create_game_object("Missing Mesh");
    const GameObjectId mesh_id = mesh_object.id();
    mesh_object.add_component<TransformComponent>();
    MeshRendererSnapshot mesh_snapshot;
    mesh_snapshot.mesh_ref = AssetHandle{"missing-mesh-uuid"};
    mesh_snapshot.material_ref = AssetHandle{"missing-material-uuid"};
    auto mesh_restore = scene.restore_component(mesh_id, mesh_snapshot);
    auto* mesh = mesh_object.component<MeshRendererComponent>();
    passed &= require(mesh_restore.success() && mesh &&
        mesh->mesh().handle.uuid == "missing-mesh-uuid" &&
        mesh->material_ref().handle.uuid == "missing-material-uuid" &&
        mesh->mesh().asset == nullptr &&
        mesh->material_ref().asset ==
            scene.asset_manager().default_material_asset(),
        "Missing Mesh/Material restore did not preserve UUID Missing state");
    const SceneMeshRenderData* missing_render = nullptr;
    const auto missing_render_data = scene.extract_render_data();
    for (const auto& data : missing_render_data.mesh_renderers)
        if (data.game_object_id == mesh_id) missing_render = &data;
    passed &= require(missing_render && !missing_render->mesh_ready &&
        !missing_render->local_bounds.valid() &&
        !missing_render->world_bounds.valid() &&
        mesh->material_ref().asset == scene.asset_manager().default_material_asset() &&
        scene.mesh_runtime_reference_count("missing-mesh-uuid") == 0,
        "Missing Mesh/Material did not enter safe render/fallback state");

    GameObject& model_object = scene.create_game_object("Missing Model");
    const GameObjectId model_id = model_object.id();
    model_object.add_component<TransformComponent>();
    const std::uint64_t model_generation_before =
        scene.model_runtime_generation(model_id);
    auto model_restore = scene.restore_component(
        model_id, ModelSnapshot{AssetHandle{"missing-model-uuid"}});
    auto* model = model_object.component<ModelComponent>();
    passed &= require(model_restore.success() && model &&
        model->model_ref().uuid == "missing-model-uuid" &&
        model->runtime_instance() == nullptr &&
        scene.model_runtime_generation(model_id) > model_generation_before &&
        scene.missing_model_instances().size() == 1,
        "Missing Model restore did not preserve UUID Missing state");
    const std::uint64_t queued_generation =
        scene.model_runtime_generation(model_id);
    auto model_removed = scene.remove_component(model_id, ComponentType::Model);
    passed &= require(model_removed.success() &&
        model_object.component<ModelComponent>() == nullptr &&
        scene.missing_model_instances().empty() &&
        scene.model_runtime_generation(model_id) > queued_generation,
        "Model Remove did not RuntimeDetach and invalidate its request generation");
    const std::uint64_t detached_generation =
        scene.model_runtime_generation(model_id);
    auto model_undo = scene.restore_component(
        model_id, *model_removed.removed_snapshot);
    model = model_object.component<ModelComponent>();
    passed &= require(model_undo.success() && model &&
        model->model_ref().uuid == "missing-model-uuid" &&
        model->runtime_instance() == nullptr &&
        scene.model_runtime_generation(model_id) > detached_generation &&
        scene.missing_model_instances().size() == 1,
        "Model Undo did not queue a fresh UUID-only Missing Model request");
    auto model_redo = scene.remove_component(model_id, ComponentType::Model);
    passed &= require(model_redo.success() &&
        model_object.component<ModelComponent>() == nullptr &&
        scene.missing_model_instances().empty(),
        "Model Redo did not detach the restored component idempotently");

    GameObject& behavior_owner = scene.create_game_object("Behavior Owner");
    behavior_owner.add_component<TransformComponent>();
    const GameObjectId behavior_owner_id = behavior_owner.id();
    auto behavior_added = scene.add_component(
        behavior_owner_id, ComponentType::Behavior);
    auto* behavior = behavior_owner.component<BehaviorComponent>();
    passed &= require(behavior_added.success() && behavior,
        "Behavior Add did not create a safe component");
    behavior->set_behavior_type_id({"missing.behavior.type"});
    behavior->serialized_properties().push_back(
        {"asset", BehaviorAssetUuid{"missing-asset-uuid"}});
    auto behavior_removed = scene.remove_component(
        behavior_owner_id, ComponentType::Behavior);
    passed &= require(behavior_removed.success() &&
            behavior_owner.component<BehaviorComponent>() == nullptr &&
            behavior_removed.removed_snapshot.has_value(),
        "Behavior Remove did not capture an Undo snapshot");
    passed &= require(scene.restore_component(
            behavior_owner_id, *behavior_removed.removed_snapshot).success(),
        "Behavior Undo restore failed");
    behavior = behavior_owner.component<BehaviorComponent>();
    const auto* asset_property = behavior ? [&]() -> const SerializedBehaviorProperty* {
        for (const auto& property : behavior->serialized_properties())
            if (property.property_id == "asset") return &property;
        return nullptr;
    }() : nullptr;
    passed &= require(behavior && behavior->missing_type() &&
            behavior->behavior_type_id().value == "missing.behavior.type" &&
            asset_property &&
            std::get_if<BehaviorAssetUuid>(&asset_property->value) &&
            std::get<BehaviorAssetUuid>(asset_property->value).value ==
                "missing-asset-uuid",
        "Behavior Undo did not preserve Missing Type/property identity");

    GameObject& missing_dependency = scene.create_game_object("No Transform");
    auto dependency_result = scene.add_component(
        missing_dependency.id(), ComponentType::Camera);
    passed &= require(
        dependency_result.status == SceneComponentMutationStatus::InvalidComponent &&
        missing_dependency.component_count() == 0,
        "Dependency failure left a partially initialized component");

    Scene persistence_scene;
    persistence_scene.create_empty_scene();
    GameObject& composite = persistence_scene.create_game_object("Composite");
    const GameObjectId composite_id = composite.id();
    composite.add_component<TransformComponent>();
    composite.component<TransformComponent>()->local_transform().position =
        glm::vec3(3.0f, 4.0f, 5.0f);
    passed &= require(
        persistence_scene.restore_component(composite_id,
            CameraSnapshot{63.0f, 0.25f, 750.0f}).success() &&
        persistence_scene.restore_component(composite_id,
            DirectionalLightSnapshot{glm::vec3(0.2f, 0.4f, 0.8f), 2.5f})
                .success() &&
        persistence_scene.restore_component(composite_id,
            MeshRendererSnapshot{AssetHandle{"missing-mesh:persist"},
                AssetHandle{"missing-material:persist"}, Material{}})
                .success() &&
        persistence_scene.restore_component(composite_id,
            ModelSnapshot{AssetHandle{"missing-model:persist"}}).success() &&
        persistence_scene.restore_component(composite_id,
            BehaviorSnapshot{BehaviorTypeId{"missing.behavior.persist"}, true,
                {{"enabled_flag", true}, {"count", std::int32_t{7}},
                 {"speed", 1.25f}, {"offset", glm::vec2(2.0f, 3.0f)},
                 {"axis", glm::vec3(0.0f, 1.0f, 0.0f)},
                 {"label", std::string("persisted")},
                 {"target", composite_id},
                 {"asset", BehaviorAssetUuid{"missing-asset:persist"}}}, 50})
                .success(),
        "Composite component setup failed");
    const std::filesystem::path scene_path =
        std::filesystem::temp_directory_path() /
        "nexus-component-lifecycle.scene";
    passed &= require(persistence_scene.save_to_file(scene_path),
        "Component Scene save failed");
    std::ifstream saved_file(scene_path, std::ios::binary);
    std::ostringstream saved_stream;
    saved_stream << saved_file.rdbuf();
    const std::string saved_json = saved_stream.str();
    passed &= require(saved_json.find("runtime_instance") == std::string::npos &&
        saved_json.find("runtime_state") == std::string::npos &&
        saved_json.find("runtime_instance_generation") == std::string::npos &&
        saved_json.find("GpuMesh") == std::string::npos &&
        saved_json.find("Vulkan") == std::string::npos &&
        saved_json.find("UploadTicket") == std::string::npos,
        "Scene serialization leaked Runtime/GPU state");

    Scene reopened_scene;
    passed &= require(reopened_scene.load_from_file(scene_path),
        "Saved component Scene could not be reopened");
    GameObject* reopened = reopened_scene.game_object(composite_id);
    const auto* reopened_camera = reopened
        ? reopened->component<CameraComponent>() : nullptr;
    const auto* reopened_light = reopened
        ? reopened->component<DirectionalLightComponent>() : nullptr;
    const auto* reopened_mesh = reopened
        ? reopened->component<MeshRendererComponent>() : nullptr;
    const auto* reopened_model = reopened
        ? reopened->component<ModelComponent>() : nullptr;
    const auto* reopened_behavior = reopened
        ? reopened->component<BehaviorComponent>() : nullptr;
    passed &= require(reopened && reopened->component_count() == 6 &&
        reopened_camera && reopened_camera->field_of_view_degrees() == 63.0f &&
        reopened_light && reopened_light->intensity() == 2.5f &&
        reopened_mesh && reopened_mesh->mesh().handle.uuid ==
            "missing-mesh:persist" &&
        reopened_mesh->material_ref().handle.uuid ==
            "missing-material:persist" &&
        reopened_model && reopened_model->model_ref().uuid ==
            "missing-model:persist" &&
        reopened_model->runtime_instance() == nullptr &&
        reopened_behavior && reopened_behavior->missing_type() &&
        reopened_behavior->behavior_type_id().value ==
            "missing.behavior.persist" &&
        reopened_behavior->serialized_properties().size() == 8 &&
        reopened_behavior->runtime_instance_generation() == 0,
        "Scene reopen did not restore the real component set and UUID state");
    std::error_code remove_error;
    std::filesystem::remove(scene_path, remove_error);

    GameObject& script_owner = scene.create_game_object("Script Owner");
    auto* script_component = script_owner.add_component<ScriptComponent>(
        "script-asset-uuid", "Example.PlayerBehavior", true);
    const std::size_t missing_count = scene.mark_script_asset_missing(
        "script-asset-uuid", "C# Script source was deleted");
    passed &= require(missing_count == 1 && script_component &&
        script_component->script_asset_uuid() == "script-asset-uuid" &&
        script_component->runtime_state() == ScriptRuntimeState::Missing &&
        std::string(script_runtime_state_name(script_component->runtime_state())) ==
            "Missing Script",
        "Deleting a C# Script did not preserve its UUID and enter Missing Script");

    Scene collider_scene;
    collider_scene.create_empty_scene();
    GameObject& collider_object = collider_scene.create_game_object("工业模型碰撞体");
    collider_object.add_component<TransformComponent>();
    collider_object.add_component<ModelComponent>(
        AssetHandle{"missing-industrial-model"}, nullptr);
    const GameObjectId collider_id = collider_object.id();
    passed &= require(!collider_object.component<BoxColliderComponent>() &&
            !collider_object.component<SphereColliderComponent>(),
        "Model GameObject received an automatic Collider");
    passed &= require(collider_scene.add_component(
            collider_id, ComponentType::BoxCollider).success(),
        "Explicit Box Collider add failed");
    auto* collider = collider_object.component<BoxColliderComponent>();
    passed &= require(collider_scene.add_component(
            collider_id, ComponentType::Rigidbody).success() &&
            collider_object.component<RigidbodyComponent>()->set_mass(3.0f) &&
            collider_object.component<RigidbodyComponent>()->set_interpolation(
                RigidbodyInterpolation::Interpolate) &&
            collider_object.component<RigidbodyComponent>()->set_collision_detection(
                RigidbodyCollisionDetection::Continuous) &&
            collider_object.component<RigidbodyComponent>()->set_max_linear_velocity(18.0f),
        "Rigidbody Add Component or Mass setup failed");
    passed &= require(collider && collider->set_size({2.0f, 3.0f, 4.0f}) &&
            collider_scene.set_game_object_layer(collider_id, 9) &&
            collider->set_center({0.5f, 0.0f, -1.0f}) &&
            collider->set_layer(4) &&
            collider->set_friction(0.7f) && collider->set_restitution(0.4f) &&
            !collider_object.add_component<SphereColliderComponent>() &&
            !collider_scene.add_component(collider_id,
                ComponentType::SphereCollider).success(),
        "Box/Sphere mutual exclusion or Collider values failed");
    auto removed_collider = collider_scene.remove_component(
        collider_id, ComponentType::BoxCollider);
    passed &= require(removed_collider.success() &&
            removed_collider.removed_snapshot &&
            collider_scene.restore_component(collider_id,
                *removed_collider.removed_snapshot).success() &&
            collider_object.component<BoxColliderComponent>()->size() ==
                glm::vec3(2.0f, 3.0f, 4.0f),
        "Collider Remove/Restore lost persistent data");
    GameObject* collider_duplicate = collider_scene.duplicate_game_object(collider_id);
    passed &= require(collider_duplicate && collider_duplicate->id() != collider_id &&
            collider_duplicate->layer() == 9 &&
            collider_duplicate->component<BoxColliderComponent>() &&
            collider_duplicate->component<RigidbodyComponent>() &&
            collider_duplicate->component<RigidbodyComponent>()->mass() == 3.0f &&
            collider_duplicate->component<RigidbodyComponent>()->max_linear_velocity() == 18.0f &&
            collider_duplicate->component<BoxColliderComponent>()->friction() == 0.7f &&
            collider_duplicate->component<BoxColliderComponent>()->size() ==
                glm::vec3(2.0f, 3.0f, 4.0f),
        "Duplicate lost Collider data or reused GameObjectId");
    GameObject& sphere_object = collider_scene.create_game_object("Sphere Collider Owner");
    sphere_object.add_component<TransformComponent>();
    const GameObjectId sphere_id = sphere_object.id();
    passed &= require(collider_scene.add_component(
            sphere_id, ComponentType::SphereCollider).success() &&
            sphere_object.component<SphereColliderComponent>()->set_radius(0.75f) &&
            sphere_object.set_layer(5),
        "Sphere Collider add or radius setup failed");
    auto sphere_snapshot = capture_subtree(collider_scene, sphere_id);
    passed &= require(sphere_snapshot &&
            collider_scene.remove_game_object(sphere_id) &&
            restore_subtree(collider_scene, *sphere_snapshot, {},
                sphere_snapshot->original_sibling_index).success &&
            collider_scene.game_object(sphere_id)->component<SphereColliderComponent>() &&
            collider_scene.game_object(sphere_id)->layer() == 5 &&
            collider_scene.game_object(sphere_id)->component<SphereColliderComponent>()
                ->radius() == 0.75f,
        "Delete/restore subtree lost Sphere Collider or stable GameObjectId");
    auto bad_collider = ComponentSnapshot{BoxColliderSnapshot{}};
    std::get<BoxColliderSnapshot>(bad_collider).size.x = 0.0f;
    passed &= require(!collider_scene.restore_component(
            sphere_id, bad_collider).success() &&
            collider_scene.game_object(sphere_id)->component<SphereColliderComponent>() &&
            !collider_scene.game_object(sphere_id)->component<BoxColliderComponent>(),
        "Invalid Collider snapshot partially modified an existing object");
    const auto collider_path = std::filesystem::temp_directory_path() /
        "NexusColliderSceneRoundtrip.nscene";
    passed &= require(collider_scene.save_to_file(collider_path),
        "Scene with Collider could not be saved");
    Scene collider_reopened;
    passed &= require(collider_reopened.load_from_file(collider_path),
        "Scene with Collider could not be loaded");
    const auto* reopened_collider_object = collider_reopened.game_object(collider_id);
    const auto* reopened_collider = reopened_collider_object
        ? reopened_collider_object->component<BoxColliderComponent>() : nullptr;
    passed &= require(reopened_collider &&
            reopened_collider_object->layer() == 9 &&
            reopened_collider->size() == glm::vec3(2.0f, 3.0f, 4.0f) &&
            reopened_collider->center() == glm::vec3(0.5f, 0.0f, -1.0f) &&
            reopened_collider->layer() == 4 &&
            reopened_collider->friction() == 0.7f &&
            reopened_collider->restitution() == 0.4f &&
            reopened_collider_object->component<RigidbodyComponent>() &&
            reopened_collider_object->component<RigidbodyComponent>()->mass() == 3.0f &&
            reopened_collider_object->component<RigidbodyComponent>()->interpolation() ==
                RigidbodyInterpolation::Interpolate &&
            reopened_collider_object->component<RigidbodyComponent>()->collision_detection() ==
                RigidbodyCollisionDetection::Continuous &&
            reopened_collider_object->component<RigidbodyComponent>()->max_linear_velocity() == 18.0f &&
            reopened_collider_object->component<ModelComponent>() &&
            reopened_collider_object->component<ModelComponent>()->model_ref().uuid ==
                "missing-industrial-model",
        "Scene roundtrip lost Collider or Missing Model UUID");
    const auto* reopened_sphere_object = collider_reopened.game_object(sphere_id);
    passed &= require(reopened_sphere_object &&
            reopened_sphere_object->layer() == 5 &&
            reopened_sphere_object->component<SphereColliderComponent>() &&
            reopened_sphere_object->component<SphereColliderComponent>()->radius() == 0.75f,
        "Scene roundtrip lost Sphere Collider");
    std::error_code collider_remove_error;
    std::filesystem::remove(collider_path, collider_remove_error);
    collider_reopened.cleanup();
    collider_scene.cleanup();

    scene.cleanup();
    Log::shutdown();
    return passed ? 0 : 1;
}
