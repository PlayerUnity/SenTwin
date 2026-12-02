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
#include "../../src/scene/UICanvasComponent.h"
#include "../../src/scene/UIImageComponent.h"
#include "../../src/scene/UITextComponent.h"
#include "../../src/scene/UIButtonComponent.h"
#include "../../src/runtime/ui/UICanvasCollector.h"
#include "../../src/runtime/ui/SceneUIImageVisuals.h"
#include "../../src/runtime/ui/SceneUIButtonHitRouting.h"
#include "../../src/runtime/ui/SceneUIRectResolver.h"
#include "../../src/runtime/ui/SceneUILayoutSnapshot.h"
#include "../../src/runtime/ui/SceneUIVisibilityDiagnostics.h"
#include "../../src/runtime/ui/SceneUITextVisuals.h"
#include "../../src/runtime/ui/UITextLayout.h"
#include "../../src/runtime/SceneRuntimeMutation.h"

#include <filesystem>
#include <cstdlib>
#include <array>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <sstream>
#include <type_traits>
#include <nlohmann/json.hpp>

namespace {
bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}
} // namespace

int main() {
    using namespace sentwin::scene;
    bool passed = true;
    Log::init(std::filesystem::temp_directory_path() /
              "SenTwinSceneComponentMutationTestLogs");

    // Independent runtime host: value Registry install never scans/writes.
    const auto runtime_root = std::filesystem::temp_directory_path() / ("SenTwinRuntimeAssets-" + GameObjectId::generate().value());
    const auto runtime_project = sentwin::core::ProjectContext::legacy_development(runtime_root, "Runtime", "project-runtime");
    sentwin::assets::RuntimeAssetRegistrySnapshot runtime_index;
    runtime_index.project_uuid = runtime_project.project_uuid;
    AssetManager runtime_manager;
    std::string runtime_error;
    passed &= require(runtime_manager.install_runtime_registry_snapshot(runtime_project, runtime_index, &runtime_error) &&
        !std::filesystem::exists(runtime_root) && runtime_manager.default_material_asset() != nullptr,
        "Runtime Asset initialization scanned or wrote the project");
    passed &= require(!runtime_manager.install_runtime_registry_snapshot(runtime_project, runtime_index, &runtime_error),
        "Runtime registry replaced a live AssetManager");
    runtime_manager.reload_material_assets();
    passed &= require(!std::filesystem::exists(runtime_root),
        "Scene material reload escaped read-only Runtime registry mode");
    AssetManager wrong_project_manager;
    runtime_index.project_uuid = "project-other";
    passed &= require(!wrong_project_manager.install_runtime_registry_snapshot(runtime_project, runtime_index, &runtime_error) &&
        wrong_project_manager.project_context().project_root.empty(), "Cross-project runtime registry changed AssetManager");
    runtime_manager.cleanup();

    Scene runtime_scene;
    runtime_scene.create_empty_scene();
    runtime_scene.begin_play_runtime(5, 3);
    auto& runtime_object = runtime_scene.create_game_object("Runtime mutation target");
    runtime_object.add_component<TransformComponent>();
    sentwin::runtime::RuntimeMutationRequest runtime_request;
    runtime_request.kind = sentwin::runtime::RuntimeMutationRequest::Kind::SetTransform;
    runtime_request.target_id = runtime_object.id();
    runtime_request.play_session_generation = sentwin::runtime::PlaySessionGeneration{3};
    runtime_request.runtime_epoch = sentwin::runtime::RuntimeEpoch{5};
    Transform runtime_transform; runtime_transform.position = {2,3,4};
    runtime_request.value = runtime_transform;
    passed &= require(sentwin::runtime::apply_scene_runtime_mutation(runtime_scene, runtime_request, true).success() &&
        runtime_object.component<TransformComponent>()->local_transform().position == runtime_transform.position,
        "Shared mutation gateway did not update Runtime Scene");
    runtime_request.runtime_epoch = sentwin::runtime::RuntimeEpoch{4};
    passed &= require(!sentwin::runtime::apply_scene_runtime_mutation(runtime_scene, runtime_request, true).success(),
        "Shared mutation gateway accepted stale Runtime Epoch");
    runtime_scene.begin_stop_runtime(6);
    passed &= require(!sentwin::runtime::apply_scene_runtime_mutation(runtime_scene, runtime_request, true).success(),
        "Shared mutation gateway accepted work after Stop");
    runtime_scene.cleanup();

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
            scene.asset_manager().missing_material_asset(),
        "Missing Mesh/Material restore did not preserve UUID Missing state");
    const SceneMeshRenderData* missing_render = nullptr;
    const auto missing_render_data = scene.extract_render_data();
    for (const auto& data : missing_render_data.mesh_renderers)
        if (data.game_object_id == mesh_id) missing_render = &data;
    passed &= require(missing_render && !missing_render->mesh_ready &&
        !missing_render->local_bounds.valid() &&
        !missing_render->world_bounds.valid() &&
        mesh->material_ref().asset == scene.asset_manager().missing_material_asset() &&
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
        "sentwin-component-lifecycle.scene";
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
    passed &= require(reopened && !reopened->component<UICanvasComponent>() &&
        !reopened->component<UIRectComponent>(),
        "Legacy Scene without UI components did not load unchanged");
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
        "SenTwinColliderSceneRoundtrip.nscene";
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

    Scene canvas_scene;
    canvas_scene.create_empty_scene();
    auto& canvas_a = canvas_scene.create_game_object("Canvas A");
    const auto canvas_a_id = canvas_a.id();
    canvas_a.add_component<TransformComponent>();
    auto canvas_add = canvas_scene.add_component(canvas_a_id, ComponentType::UICanvas);
    passed &= require(canvas_add.success(), "UI Canvas could not be added");
    sentwin::runtime::ui::UiCanvasData canvas_data;
    canvas_data.reference_resolution = {1280.0f, 720.0f};
    canvas_data.sort_order = 5;
    canvas_data.match_width_or_height = 0.25f;
    passed &= require(canvas_a.component<UICanvasComponent>()->set_data(canvas_data),
        "UI Canvas rejected valid data");
    auto& canvas_b = canvas_scene.create_game_object("Canvas B");
    const auto canvas_b_id = canvas_b.id();
    canvas_b.add_component<TransformComponent>();
    canvas_b.add_component<UICanvasComponent>();
    auto& child = canvas_scene.create_game_object("Inactive Child Canvas");
    const auto child_id = child.id();
    child.add_component<TransformComponent>();
    child.add_component<UICanvasComponent>();
    auto& rect_child = canvas_scene.create_game_object("Rect Child");
    const auto rect_child_id = rect_child.id();
    rect_child.add_component<TransformComponent>();
    rect_child.add_component<UIRectComponent>();
    auto* image = rect_child.add_component<UIImageComponent>();
    auto* text = rect_child.add_component<UITextComponent>();
    auto text_data = text->data();
    text_data.utf8_text = "\xE4\xB8\xAD\xE6\x96\x87 UI\nLine 2";
    text_data.font_ref.uuid = "missing-font-uuid";
    text_data.horizontal_align = sentwin::runtime::ui::UiTextHorizontalAlign::Center;
    passed &= require(text->set_data(text_data), "UI Text rejected valid persistent values");
    auto image_data = image->data();
    image_data.color = {0.25f, 0.5f, 0.75f, 0.8f};
    image_data.opacity = 0.5f;
    image_data.texture_ref.uuid = "texture:missing-ui";
    image_data.maintain_aspect = false;
    passed &= require(image->set_data(image_data), "UI Image rejected valid color");
    passed &= require(canvas_scene.set_game_object_parent(child_id, canvas_a_id),
        "UI Canvas test parent setup failed");
    passed &= require(canvas_scene.set_game_object_parent(rect_child_id, canvas_a_id),
        "Rect test parent setup failed");
    auto child_rect_data = rect_child.component<UIRectComponent>()->data();
    child_rect_data.anchor_min = {0.0f, 0.0f};
    child_rect_data.anchor_max = {1.0f, 1.0f};
    child_rect_data.size_delta = {-100.0f, -50.0f};
    child_rect_data.minimum_size = {32.0f, 24.0f};
    child_rect_data.rotation_degrees = 37.0f;
    passed &= require(rect_child.component<UIRectComponent>()->set_data(child_rect_data),
        "Rect test data rejected");
    auto layout = sentwin::runtime::ui::resolve_scene_rect(
        canvas_scene, rect_child_id, {1280.0f, 720.0f});
    passed &= require(layout.valid() &&
        layout.logical_rect.size.x == 1180.0f &&
        layout.logical_rect.size.y == 670.0f,
        "Stretched child Rect ignored Canvas resolution or negative Size Delta");
    passed &= require(sentwin::runtime::ui::resolve_scene_rect(
            canvas_scene, rect_child_id, {0.0f, 720.0f}).status ==
            sentwin::runtime::ui::UiRectLayoutStatus::ZeroViewport,
        "Zero Game View width was not rejected safely");
    auto parent_rect = canvas_a.add_component<UIRectComponent>();
    auto parent_rect_data = parent_rect->data();
    parent_rect_data.anchor_min = {0.0f, 0.0f};
    parent_rect_data.anchor_max = {0.0f, 0.0f};
    parent_rect_data.pivot = {0.0f, 0.0f};
    parent_rect_data.size_delta = {600.0f, 400.0f};
    passed &= require(parent_rect->set_data(parent_rect_data),
        "Parent Rect setup failed");
    layout = sentwin::runtime::ui::resolve_scene_rect(
        canvas_scene, rect_child_id, {1280.0f, 720.0f});
    passed &= require(layout.valid() && layout.logical_rect.min.x == 50.0f &&
        layout.logical_rect.min.y == 25.0f &&
        layout.logical_rect.size.x == 500.0f &&
        layout.logical_rect.size.y == 350.0f,
        "Child Rect did not follow parent Rect or Pivot");
    const auto original_layout_fingerprint = layout.dependency_fingerprint;
    const auto resized_rect_layout = sentwin::runtime::ui::resolve_scene_rect(
        canvas_scene, rect_child_id, {2560.0f, 1440.0f});
    passed &= require(resized_rect_layout.valid() &&
        resized_rect_layout.dependency_fingerprint != original_layout_fingerprint,
        "Game View resize did not invalidate Rect layout identity");
    const auto resized_canvas = sentwin::runtime::ui::canvas_layout(
        canvas_data, {2560.0f, 1440.0f});
    passed &= require(resized_canvas.valid() && resized_canvas.canvas_scale == 2.0f &&
        resized_canvas.logical_rect.size.x == 1280.0f,
        "Canvas scale did not react to Game View resize");
    auto pixel_canvas = canvas_data;
    pixel_canvas.scale_mode = sentwin::runtime::ui::UiCanvasScaleMode::ConstantPixelSize;
    const auto pixel_layout = sentwin::runtime::ui::canvas_layout(
        pixel_canvas, {2560.0f, 1440.0f});
    passed &= require(pixel_layout.valid() && pixel_layout.canvas_scale == 1.0f &&
        pixel_layout.logical_rect.size.x == 2560.0f,
        "Constant Pixel Size did not preserve 1:1 logical dimensions");
    parent_rect_data.size_delta.x = 700.0f;
    parent_rect->set_data(parent_rect_data);
    layout = sentwin::runtime::ui::resolve_scene_rect(
        canvas_scene, rect_child_id, {1280.0f, 720.0f});
    passed &= require(layout.valid() && layout.logical_rect.size.x == 600.0f,
        "Parent Rect change did not invalidate child result");
    passed &= require(layout.dependency_fingerprint != original_layout_fingerprint,
        "Parent Rect change did not advance dependency fingerprint");
    parent_rect_data.size_delta.x = 600.0f;
    parent_rect->set_data(parent_rect_data);
    child_rect_data.size_delta = {-1000.0f, -1000.0f};
    rect_child.component<UIRectComponent>()->set_data(child_rect_data);
    layout = sentwin::runtime::ui::resolve_scene_rect(
        canvas_scene, rect_child_id, {1280.0f, 720.0f});
    passed &= require(layout.valid() && layout.logical_rect.size.x == 32.0f &&
        layout.logical_rect.size.y == 24.0f,
        "Negative resolved Rect size did not clamp to Minimum Size");
    rect_child.component<UIRectComponent>()->set_data(
        [&] { auto data = child_rect_data; data.size_delta = {-100.0f, -50.0f}; return data; }());
    auto& orphan_rect = canvas_scene.create_game_object("Orphan Rect");
    const auto orphan_id = orphan_rect.id();
    orphan_rect.add_component<TransformComponent>();
    orphan_rect.add_component<UIRectComponent>();
    passed &= require(sentwin::runtime::ui::resolve_scene_rect(
            canvas_scene, orphan_id, {1280.0f, 720.0f}).status ==
            sentwin::runtime::ui::UiRectLayoutStatus::NoCanvas,
        "Rect without Canvas did not report NoCanvas");
    canvas_a.set_active(false);
    passed &= require(sentwin::runtime::ui::capture_scene_ui_image_visuals(
            canvas_scene).empty(),
        "Inactive Canvas parent still produced Image visual");
    passed &= require(sentwin::runtime::ui::resolve_scene_rect(
            canvas_scene, rect_child_id, {1280.0f, 720.0f}).status ==
            sentwin::runtime::ui::UiRectLayoutStatus::Inactive,
        "Inactive parent did not disable child Rect layout");
    auto collected = sentwin::runtime::ui::collect_active_canvases(canvas_scene);
    passed &= require(collected.size() == 1 && collected.front().game_object_id == canvas_b_id,
        "Inactive parent did not exclude child Canvas");
    canvas_a.set_active(true);
    auto image_visuals = sentwin::runtime::ui::capture_scene_ui_image_visuals(canvas_scene);
    passed &= require(image_visuals.size() == 1 &&
        image_visuals.front().game_object_id == rect_child_id &&
        image_visuals.front().color.a == 0.4f &&
        image_visuals.front().texture_ref.uuid == "texture:missing-ui" &&
        !image_visuals.front().maintain_aspect,
        "Image color/opacity was not collected as a value-only visual");
    image_data.enabled = false;
    image->set_data(image_data);
    passed &= require(sentwin::runtime::ui::capture_scene_ui_image_visuals(
            canvas_scene).empty(), "Disabled Image still produced a visual");
    image_data.enabled = true;
    image->set_data(image_data);
    collected = sentwin::runtime::ui::collect_active_canvases(canvas_scene);
    passed &= require(collected.size() == 3 &&
        collected[0].game_object_id == std::min(canvas_b_id, child_id) &&
        collected[1].game_object_id == std::max(canvas_b_id, child_id) &&
        collected[2].game_object_id == canvas_a_id,
        "Canvas collection order is not stable by sort order and GameObjectId");
    auto* duplicate_canvas = canvas_scene.duplicate_game_object(canvas_a_id);
    passed &= require(duplicate_canvas && duplicate_canvas->id() != canvas_a_id &&
        duplicate_canvas->component<UICanvasComponent>() &&
        duplicate_canvas->component<UICanvasComponent>()->data().sort_order == 5,
        "Duplicating a Canvas lost persistent settings");
    auto removed_canvas = canvas_scene.remove_component(canvas_a_id, ComponentType::UICanvas);
    passed &= require(removed_canvas.success() &&
        !canvas_scene.game_object(canvas_a_id)->component<UICanvasComponent>() &&
        canvas_scene.restore_component(canvas_a_id, *removed_canvas.removed_snapshot).success(),
        "Canvas remove/restore did not preserve snapshot");
    auto canvas_subtree = capture_subtree(canvas_scene, canvas_a_id);
    passed &= require(canvas_subtree && canvas_scene.remove_game_object(canvas_a_id) &&
        !canvas_scene.game_object(canvas_a_id) &&
        restore_subtree(canvas_scene, *canvas_subtree, {},
            canvas_subtree->original_sibling_index).success &&
        canvas_scene.game_object(canvas_a_id)->component<UICanvasComponent>() &&
        canvas_scene.game_object(child_id)->component<UICanvasComponent>() &&
        canvas_scene.game_object(rect_child_id)->component<UIRectComponent>() &&
        canvas_scene.game_object(rect_child_id)->component<UIImageComponent>() &&
        canvas_scene.game_object(rect_child_id)->component<UITextComponent>(),
        "Deleting/restoring a Canvas subtree lost components or stable IDs");
    auto button_created = canvas_scene.make_game_object_snapshot(
        GameObjectSnapshotKind::UIButton, canvas_a_id);
    const GameObjectId button_id = button_created.id;
    passed &= require(canvas_scene.restore_game_object_snapshot(button_created) &&
        canvas_scene.game_object(button_id) &&
        canvas_scene.game_object(button_id)->component<UIRectComponent>() &&
        canvas_scene.game_object(button_id)->component<UIImageComponent>() &&
        canvas_scene.game_object(button_id)->component<UIButtonComponent>() &&
        button_created.children.size() == 1 &&
        canvas_scene.game_object(button_created.children[0].id)->component<UITextComponent>(),
        "Button creation did not reuse Rect/Image/Text child");
    auto button_removed = canvas_scene.remove_component(button_id, ComponentType::UIButton);
    passed &= require(button_removed.success() &&
        canvas_scene.restore_component(button_id, *button_removed.removed_snapshot).success(),
        "Button Remove/Undo restore failed");
    auto* button_duplicate = canvas_scene.duplicate_game_object(button_id);
    passed &= require(button_duplicate && button_duplicate->id() != button_id &&
        button_duplicate->component<UIButtonComponent>(),
        "Button Duplicate lost its component");
    const std::array<sentwin::runtime::ui::UiButtonPresentation, 1> pressed_button{{
        {button_id, sentwin::runtime::ui::UiButtonVisualState::Pressed}}};
    const auto pressed_visuals = sentwin::runtime::ui::capture_scene_ui_image_visuals(
        canvas_scene, pressed_button);
    const auto pressed_visual = std::ranges::find_if(pressed_visuals,
        [&](const auto& visual) { return visual.game_object_id == button_id; });
    passed &= require(pressed_visual != pressed_visuals.end() &&
        pressed_visual->color.r < 0.25f,
        "Pressed Button did not tint its existing Image");
    std::array<sentwin::runtime::ui::UIDrawCommand, 2> button_hits{};
    button_hits[0].game_object_id = button_id;
    button_hits[1].game_object_id = button_created.children[0].id;
    sentwin::runtime::ui::route_button_hit_targets(canvas_scene, button_hits);
    passed &= require(button_hits[0].game_object_id == button_id &&
        button_hits[1].game_object_id == button_id &&
        button_hits[0].raycast_target && button_hits[1].raycast_target,
        "Button and child Text did not resolve to one event target");
    auto* button_component = canvas_scene.game_object(button_id)->component<UIButtonComponent>();
    auto disabled_data = button_component->data();
    disabled_data.interactable = false;
    button_component->set_data(disabled_data);
    button_hits[0].game_object_id = button_id;
    button_hits[0].raycast_target = true;
    sentwin::runtime::ui::route_button_hit_targets(canvas_scene,
        std::span<sentwin::runtime::ui::UIDrawCommand>(button_hits.data(), 1));
    passed &= require(!button_hits[0].raycast_target,
        "Disabled Button remained hit-testable");
    disabled_data.interactable = true;
    disabled_data.state_colors[static_cast<std::size_t>(
        sentwin::runtime::ui::UiButtonVisualState::Hovered)] =
        {0.2f, 0.4f, 0.6f, 1.0f};
    button_component->set_data(disabled_data);
    canvas_scene.game_object(canvas_a_id)->set_active(false);
    button_hits[0].game_object_id = button_id;
    button_hits[0].raycast_target = true;
    sentwin::runtime::ui::route_button_hit_targets(canvas_scene,
        std::span<sentwin::runtime::ui::UIDrawCommand>(button_hits.data(), 1));
    passed &= require(!button_hits[0].raycast_target,
        "Inactive parent left child Button hit-testable");
    canvas_scene.game_object(canvas_a_id)->set_active(true);
    const auto canvas_path = std::filesystem::temp_directory_path() / "SenTwinUICanvasRoundtrip.nscene";
    passed &= require(canvas_scene.save_to_file(canvas_path), "Canvas Scene save failed");
    Scene canvas_loaded;
    passed &= require(canvas_loaded.load_from_file(canvas_path), "Canvas Scene load failed");
    const auto* loaded_canvas_object = canvas_loaded.game_object(canvas_a_id);
    const auto* loaded_canvas = loaded_canvas_object
        ? loaded_canvas_object->component<UICanvasComponent>() : nullptr;
    passed &= require(loaded_canvas &&
        loaded_canvas->data().reference_resolution.x == 1280.0f &&
        loaded_canvas->data().sort_order == 5 &&
        loaded_canvas->data().match_width_or_height == 0.25f,
        "Canvas Scene roundtrip lost data");
    const auto* loaded_child = canvas_loaded.game_object(rect_child_id);
    passed &= require(loaded_child && loaded_child->component<UIRectComponent>() &&
        loaded_child->component<UIRectComponent>()->data().minimum_size.x == 32.0f &&
        loaded_child->component<UIRectComponent>()->data().rotation_degrees == 37.0f,
        "Scene roundtrip lost child Rect data");
    passed &= require(loaded_child && loaded_child->component<UIImageComponent>() &&
        loaded_child->component<UIImageComponent>()->data().color.g == 0.5f &&
        loaded_child->component<UIImageComponent>()->data().opacity == 0.5f &&
        loaded_child->component<UIImageComponent>()->data().texture_ref.uuid ==
            "texture:missing-ui" &&
        !loaded_child->component<UIImageComponent>()->data().maintain_aspect,
        "Scene roundtrip lost UI Image color, opacity, Texture UUID, or aspect mode");
    passed &= require(loaded_child && loaded_child->component<UITextComponent>() &&
        loaded_child->component<UITextComponent>()->data().utf8_text == text_data.utf8_text &&
        loaded_child->component<UITextComponent>()->data().font_ref.uuid ==
            "missing-font-uuid" &&
        loaded_child->component<UITextComponent>()->data().horizontal_align ==
            sentwin::runtime::ui::UiTextHorizontalAlign::Center,
        "Scene roundtrip lost UTF-8 Text, alignment, or Missing Font UUID");
    passed &= require(canvas_loaded.game_object(button_id) &&
        canvas_loaded.game_object(button_id)->component<UIButtonComponent>() &&
        canvas_loaded.game_object(button_created.children[0].id) &&
        canvas_loaded.game_object(button_created.children[0].id)->component<UITextComponent>() &&
        canvas_loaded.game_object(button_id)->component<UIButtonComponent>()->data()
            .state_colors[static_cast<std::size_t>(
                sentwin::runtime::ui::UiButtonVisualState::Hovered)].g == 0.4f,
        "Scene roundtrip lost Button color or its Text child");
    const auto captured_layout = sentwin::runtime::ui::capture_scene_ui_layout_snapshot(
        canvas_loaded, "project", "reopened-scene", canvas_loaded.lifetime_generation());
    bool captured_canvas = false;
    bool captured_rect = false;
    for (const auto& node : captured_layout.nodes) {
        if (node.id == canvas_a_id)
            captured_canvas = node.canvas.has_value() &&
                node.canvas->reference_resolution.x == 1280.0f;
        if (node.id == rect_child_id)
            captured_rect = node.rect.has_value() &&
                node.parent_id == canvas_a_id &&
                node.rect->minimum_size.x == 32.0f && node.rect->rotation_degrees == 37.0f;
    }
    passed &= require(captured_canvas && captured_rect,
        "Scene UI layout capture lost value-only Canvas/Rect hierarchy data");
    const auto source_subtree=sentwin::scene::capture_subtree(canvas_scene,rect_child_id);
    const auto copy=source_subtree ? sentwin::scene::clone_subtree_snapshot(*source_subtree,"Rect copy") : std::nullopt;
    passed &= require(copy && std::any_of(copy->snapshot.root.components.begin(),copy->snapshot.root.components.end(),
        [](const auto& component){const auto* rect=std::get_if<sentwin::scene::UIRectSnapshot>(&component);return rect && rect->data.rotation_degrees==37.f;}),
        "Duplicate lost UI Rect rotation");
    {
        std::ifstream input(canvas_path);auto document=nlohmann::json::parse(input);input.close();
        const auto strip=[&](auto&& self,nlohmann::json& value)->void {
            if(value.is_object()) value.erase("rotation_degrees");
            if(value.is_structured()) for(auto& child:value) self(self,child);
        };
        strip(strip,document);std::ofstream output(canvas_path);output<<document.dump(2);output.close();
        Scene legacy;
        passed &= require(legacy.load_from_file(canvas_path) && legacy.game_object(rect_child_id) &&
            legacy.game_object(rect_child_id)->component<UIRectComponent>()->data().rotation_degrees==0.f,
            "Legacy Scene without UI rotation did not default to zero");
        legacy.cleanup();
    }
    std::error_code canvas_remove_error;
    std::filesystem::remove(canvas_path, canvas_remove_error);
    canvas_loaded.cleanup();
    canvas_scene.cleanup();

    Scene ui_create_scene;
    ui_create_scene.create_empty_scene();
    const auto canvas_create = ui_create_scene.make_game_object_snapshot(
        GameObjectSnapshotKind::UICanvas, {});
    const auto rect_create = ui_create_scene.make_game_object_snapshot(
        GameObjectSnapshotKind::UIEmpty, canvas_create.id);
    std::string ui_create_error;
    passed &= require(ui_create_scene.restore_game_object_snapshot(
        canvas_create, &ui_create_error) &&
        ui_create_scene.restore_game_object_snapshot(rect_create, &ui_create_error),
        "Hierarchy UI creation snapshots failed to restore");
    passed &= require(ui_create_scene.game_object(canvas_create.id) &&
        ui_create_scene.game_object(canvas_create.id)->component<UICanvasComponent>() &&
        ui_create_scene.game_object(rect_create.id) &&
        ui_create_scene.game_object(rect_create.id)->component<UIRectComponent>() &&
        ui_create_scene.game_object(rect_create.id)->parent_id() == canvas_create.id,
        "Hierarchy UI creation lost Canvas, Rect, or Parent");
    auto ui_undo_snapshot = ui_create_scene.capture_game_object_subtree(canvas_create.id);
    passed &= require(ui_undo_snapshot && ui_undo_snapshot->ui_canvas &&
        ui_undo_snapshot->children.size() == 1 &&
        ui_undo_snapshot->children.front().ui_rect &&
        ui_create_scene.remove_game_object_for_command(canvas_create.id) &&
        ui_create_scene.restore_game_object_snapshot(*ui_undo_snapshot, &ui_create_error) &&
        ui_create_scene.game_object(rect_create.id)->parent_id() == canvas_create.id,
        "Create command Undo/Redo snapshot lost UI components or stable IDs");
    const auto image_create = ui_create_scene.make_game_object_snapshot(
        GameObjectSnapshotKind::UIImage, canvas_create.id);
    passed &= require(ui_create_scene.restore_game_object_snapshot(
            image_create, &ui_create_error) &&
        ui_create_scene.game_object(image_create.id)->component<UIRectComponent>() &&
        ui_create_scene.game_object(image_create.id)->component<UIImageComponent>() &&
        ui_create_scene.game_object(image_create.id)->parent_id() == canvas_create.id,
        "Hierarchy Image creation did not create Rect and Image together");
    const auto image_undo = ui_create_scene.capture_game_object_subtree(image_create.id);
    passed &= require(image_undo && image_undo->ui_image && image_undo->ui_rect &&
        ui_create_scene.remove_game_object_for_command(image_create.id) &&
        ui_create_scene.restore_game_object_snapshot(*image_undo, &ui_create_error) &&
        ui_create_scene.game_object(image_create.id)->component<UIImageComponent>(),
        "Image Create Undo/Redo lost its stable ID or component data");
    const auto text_create = ui_create_scene.make_game_object_snapshot(
        GameObjectSnapshotKind::UIText, canvas_create.id);
    passed &= require(ui_create_scene.restore_game_object_snapshot(
            text_create, &ui_create_error) &&
        ui_create_scene.game_object(text_create.id)->component<UIRectComponent>() &&
        ui_create_scene.game_object(text_create.id)->component<UITextComponent>(),
        "Hierarchy Text creation did not create Rect and Text together");
    auto* ui_text = ui_create_scene.game_object(text_create.id)->component<UITextComponent>();
    auto created_text_data = ui_text->data();
    created_text_data.utf8_text = "\xE4\xB8\xAD\xE6\x96\x87 Text";
    created_text_data.font_ref.uuid = "missing-font-uuid";
    passed &= require(ui_text->set_data(created_text_data), "UI Text rejected UTF-8 data");
    const auto text_undo = ui_create_scene.capture_game_object_subtree(text_create.id);
    passed &= require(text_undo && text_undo->ui_text &&
        ui_create_scene.remove_game_object_for_command(text_create.id) &&
        ui_create_scene.restore_game_object_snapshot(*text_undo, &ui_create_error) &&
        ui_create_scene.game_object(text_create.id)->component<UITextComponent>()->data().font_ref.uuid ==
            "missing-font-uuid", "Text Create Undo/Redo lost missing font UUID");
    auto other_canvas = ui_create_scene.make_game_object_snapshot(
        GameObjectSnapshotKind::UICanvas, {});
    passed &= require(ui_create_scene.restore_game_object_snapshot(
        other_canvas, &ui_create_error) &&
        ui_create_scene.set_game_object_parent(rect_create.id, other_canvas.id) &&
        ui_create_scene.game_object(rect_create.id)->parent_id() == other_canvas.id &&
        sentwin::runtime::ui::resolve_scene_rect(ui_create_scene,
            rect_create.id, {1280.0f, 720.0f}).valid(),
        "UI object reparent did not use ordinary GameObject hierarchy");
    passed &= require(ui_create_scene.remove_component(
            other_canvas.id, ComponentType::UICanvas).success() &&
        sentwin::runtime::ui::resolve_scene_rect(ui_create_scene,
            rect_create.id, {1280.0f, 720.0f}).status ==
            sentwin::runtime::ui::UiRectLayoutStatus::NoCanvas,
        "Removing a Canvas did not leave child UI Rect in a safe state");
    // UI Editor consumes this exact Runtime visual adapter, including Button
    // state tint; it must not invent a different Normal/Disabled appearance.
    const auto button_preview = ui_create_scene.make_game_object_snapshot(
        GameObjectSnapshotKind::UIButton, canvas_create.id);
    passed &= require(ui_create_scene.restore_game_object_snapshot(button_preview, &ui_create_error),
        "Preview Button creation failed");
    const auto normal_visuals = sentwin::runtime::ui::capture_scene_ui_image_visuals(ui_create_scene);
    auto button_data = ui_create_scene.game_object(button_preview.id)->component<UIButtonComponent>()->data();
    button_data.interactable = false;
    ui_create_scene.game_object(button_preview.id)->component<UIButtonComponent>()->set_data(button_data);
    const auto disabled_visuals = sentwin::runtime::ui::capture_scene_ui_image_visuals(ui_create_scene);
    bool preview_tint_ok = false;
    for (const auto& normal : normal_visuals) if (normal.game_object_id == button_preview.id)
        for (const auto& disabled : disabled_visuals) if (disabled.game_object_id == normal.game_object_id)
            preview_tint_ok = disabled.color.a < normal.color.a && disabled.color.r < normal.color.r;
    passed &= require(preview_tint_ok, "Shared UI Editor/Runtime Button visual state tint missing");
    // UI Editor uses the same ordinary subtree clipboard, without copying/deleting assets.
    auto copied_button = sentwin::scene::capture_subtree(ui_create_scene, button_preview.id, &ui_create_error);
    auto cloned_button = copied_button ? sentwin::scene::clone_subtree_snapshot(ui_create_scene, *copied_button, &ui_create_error) :
        std::optional<sentwin::scene::ClonedGameObjectSubtreeSnapshot>{};
    passed &= require(cloned_button && cloned_button->snapshot.root_id != button_preview.id &&
        sentwin::scene::restore_subtree(ui_create_scene, cloned_button->snapshot, canvas_create.id, 100).success,
        "UI clipboard duplicate did not create independent stable IDs");
    if (cloned_button) {
        const auto duplicate_id = cloned_button->snapshot.root_id;
        passed &= require(ui_create_scene.game_object(duplicate_id)->parent_id() == canvas_create.id &&
            ui_create_scene.game_object(duplicate_id)->component<UIButtonComponent>() &&
            ui_create_scene.game_object(duplicate_id)->children().size() == 1,
            "UI duplicate lost parent, Button, or label subtree");
        auto deleted = ui_create_scene.capture_game_object_subtree(duplicate_id);
        passed &= require(deleted && ui_create_scene.remove_game_object_for_command(duplicate_id) &&
            ui_create_scene.game_object(button_preview.id) &&
            ui_create_scene.restore_game_object_snapshot(*deleted, &ui_create_error),
            "UI delete/restore changed original or lost stable ID");
    }
    const auto ui_workflow_path = std::filesystem::temp_directory_path() /
        ("ui-workflow-" + GameObjectId::generate().value() + ".scene");
    passed &= require(ui_create_scene.save_to_file(ui_workflow_path), "UI creation Scene save failed");
    Scene ui_workflow_loaded;
    passed &= require(ui_workflow_loaded.load_from_file(ui_workflow_path) &&
        ui_workflow_loaded.game_object(button_preview.id) &&
        ui_workflow_loaded.game_object(button_preview.id)->parent_id() == canvas_create.id &&
        ui_workflow_loaded.game_object(text_create.id)->component<UITextComponent>()->data().font_ref.uuid == "missing-font-uuid",
        "UI creation Scene reopen lost stable parent or Missing Asset UUID");
    ui_workflow_loaded.cleanup();
    std::error_code ui_workflow_remove_error;
    std::filesystem::remove(ui_workflow_path, ui_workflow_remove_error);
    ui_create_scene.cleanup();

    // No Camera/mesh required: exercise the real Scene adapters through final
    // image and UTF-8 text commands, not just hand-authored layout entries.
    {
        using namespace sentwin::runtime::ui;
        Scene minimal;
        std::string error;
        auto canvas = minimal.make_game_object_snapshot(GameObjectSnapshotKind::UICanvas, {});
        canvas.ui_canvas->scale_mode = UiCanvasScaleMode::ConstantPixelSize;
        passed &= require(minimal.restore_game_object_snapshot(canvas, &error), "Minimal Canvas creation failed");
        auto image = minimal.make_game_object_snapshot(GameObjectSnapshotKind::UIImage, canvas.id);
        image.ui_rect->size_delta = {320, 120};
        image.ui_image->color = {1, 0, 0, 1};
        passed &= require(minimal.restore_game_object_snapshot(image, &error), "Minimal red Image creation failed");
        auto text = minimal.make_game_object_snapshot(GameObjectSnapshotKind::UIText, image.id);
        text.ui_rect->anchor_min = {0, 0}; text.ui_rect->anchor_max = {1, 1};
        text.ui_rect->size_delta = {0, 0};
        text.ui_text->utf8_text = "中文 UI 验证";
        text.ui_text->font_size = 32;
        text.ui_text->horizontal_align = UiTextHorizontalAlign::Center;
        text.ui_text->vertical_align = UiTextVerticalAlign::Middle;
        passed &= require(minimal.restore_game_object_snapshot(text, &error), "Minimal Chinese Text creation failed");
        // Optional real-editor fixture export; normal CTest never writes it.
        if (const char* fixture = std::getenv("SENTWIN_UI_SMOKE_SCENE"))
            passed &= require(minimal.save_to_file(std::filesystem::u8path(fixture)), "Minimal UI fixture export failed");
        UIRuntimeLayoutSystem system;
        auto update = [&] { return system.update(capture_scene_ui_layout_snapshot(minimal, "test-project", "test-scene", minimal.lifetime_generation()), {640, 360}); };
        passed &= require(update().status == UiLayoutUpdateStatus::Ready, "Minimal UI layout failed");
        auto commands = build_ui_draw_commands(system.entries(), capture_scene_ui_image_visuals(minimal));
        passed &= require(commands.size() == 1 && commands[0].color.r == 1 && commands[0].color.g == 0 &&
            commands[0].screen_rect.min.x == 160 && commands[0].screen_rect.min.y == 120,
            "Red rectangle not visible/centered in Game pixel coordinates");
        auto primary = RuntimeFontFace::load(std::filesystem::path(SENTWIN_TEST_FONT_ROOT) / "Inter-Regular.otf");
        auto fallback = RuntimeFontFace::load("C:/Windows/Fonts/msyh.ttc");
        passed &= require(primary && fallback, "Minimal test fonts unavailable");
        RuntimeGlyphAtlas atlas(primary, fallback, 512, 2);
        const auto glyphs = build_ui_text_glyphs(system.entries(), capture_scene_ui_text_visuals(minimal), atlas);
        passed &= require(!glyphs.empty() && glyphs.front().glyph.rendered_codepoint == U'中', "Chinese Text did not reach real glyph commands");
        UiVisibilityDiagnostics input; input.width = 640; input.height = 360;
        input.stage = UiRenderStage::Recorded; input.font_ready = true;
        auto diagnose = [&] { return collect_ui_visibility_diagnostics(minimal, system.entries(), input); };
        auto report = diagnose();
        passed &= require(report.canvases == 1 && report.enabled_canvases == 1 && report.valid_rects == 2 &&
            std::ranges::all_of(report.rejected, [](auto count) { return count == 0; }), "Visible minimal UI wrongly rejected");
        auto image_data = image.ui_image.value(); image_data.opacity = 0;
        minimal.game_object(image.id)->component<UIImageComponent>()->set_data(image_data);
        passed &= require(diagnose().rejected[static_cast<std::size_t>(UiVisibilityReason::Transparent)] == 1, "Transparent rejection not diagnosed");
        image_data.opacity = 1; minimal.game_object(image.id)->component<UIImageComponent>()->set_data(image_data);
        auto rect_data = image.ui_rect.value(); rect_data.anchored_position = {10000, 0};
        minimal.game_object(image.id)->component<UIRectComponent>()->set_data(rect_data); update();
        passed &= require(diagnose().rejected[static_cast<std::size_t>(UiVisibilityReason::Clipped)] == 2 &&
            build_ui_draw_commands(system.entries(), capture_scene_ui_image_visuals(minimal)).empty(), "Offscreen UI not safely clipped/diagnosed");
        minimal.game_object(image.id)->component<UIRectComponent>()->set_data(image.ui_rect.value()); update();
        auto canvas_data = canvas.ui_canvas.value(); canvas_data.enabled = false;
        minimal.game_object(canvas.id)->component<UICanvasComponent>()->set_data(canvas_data); update();
        passed &= require(diagnose().rejected[static_cast<std::size_t>(UiVisibilityReason::DisabledLayout)] == 2,
            "Disabled Canvas not diagnosed");
        canvas_data.enabled = true; minimal.game_object(canvas.id)->component<UICanvasComponent>()->set_data(canvas_data);
        minimal.remove_component(canvas.id, ComponentType::UICanvas); update();
        passed &= require(diagnose().rejected[static_cast<std::size_t>(UiVisibilityReason::NoCanvas)] == 2, "Missing Canvas not diagnosed");
        UiDiagnosticsThrottle throttle;
        passed &= require(!throttle.sample(false, 0) && throttle.sample(true, 0) && !throttle.sample(true, 0.5) &&
            throttle.sample(true, 1) && !throttle.sample(false, 2) && throttle.sample(true, 2), "Diagnostics not opt-in/rate limited");
        minimal.cleanup();
    }
    scene.cleanup();
    Log::shutdown();
    return passed ? 0 : 1;
}
