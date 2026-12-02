#include "../../src/scene/ComponentSnapshot.h"
#include "../../src/scene/BehaviorComponent.h"
#include "../../src/scene/CameraComponent.h"
#include "../../src/scene/DirectionalLightComponent.h"
#include "../../src/scene/MeshRendererComponent.h"
#include "../../src/scene/ModelComponent.h"
#include "../../src/scene/ScriptComponent.h"
#include "../../src/scene/ColliderComponent.h"
#include "../../src/scene/UICanvasComponent.h"
#include "../../src/scene/UIRectComponent.h"
#include "../../src/scene/UIImageComponent.h"
#include "../../src/scene/UIButtonComponent.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <memory>
#include <type_traits>

namespace {
bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}
} // namespace

int main() {
    using namespace sentwin::scene;
    bool passed = true;

    static_assert(!std::is_pointer_v<TransformSnapshot>);
    static_assert(!std::is_pointer_v<CameraSnapshot>);
    static_assert(!std::is_pointer_v<DirectionalLightSnapshot>);
    static_assert(!std::is_pointer_v<MeshRendererSnapshot>);
    static_assert(!std::is_pointer_v<ModelSnapshot>);
    static_assert(!std::is_pointer_v<ComponentSnapshot>);
    static_assert(!std::is_pointer_v<UICanvasSnapshot>);
    static_assert(!std::is_pointer_v<UIRectSnapshot>);
    static_assert(!std::is_pointer_v<UIImageSnapshot>);
    static_assert(!std::is_pointer_v<UIButtonSnapshot>);
    UIButtonComponent button;
    auto button_data = button.data();
    button_data.state_colors[2] = {0.3f, 0.2f, 0.1f, 1.0f};
    passed &= require(button.set_data(button_data), "Button rejected valid colors");
    auto button_snapshot = capture_component_snapshot(button);
    UIButtonComponent restored_button;
    passed &= require(button_snapshot &&
        component_type(*button_snapshot) == ComponentType::UIButton &&
        validate_component_snapshot(*button_snapshot).success &&
        restore_component_snapshot(restored_button, *button_snapshot).success &&
        restored_button.data() == button_data,
        "Button snapshot roundtrip lost state colors");
    UIButtonSnapshot invalid_button;
    invalid_button.data.state_colors[1].a = 2.0f;
    passed &= require(!validate_component_snapshot(invalid_button).success,
        "Invalid Button state color was accepted");
    UIImageComponent image;
    auto image_data = image.data();
    image_data.color = {0.1f, 0.2f, 0.3f, 0.6f};
    image_data.opacity = 0.4f;
    image_data.texture_ref.uuid = "texture:missing-ui";
    image_data.maintain_aspect = false;
    passed &= require(image.set_data(image_data), "Image rejected valid data");
    auto image_snapshot = capture_component_snapshot(image);
    UIImageComponent restored_image;
    passed &= require(image_snapshot &&
        validate_component_snapshot(*image_snapshot).success &&
        restore_component_snapshot(restored_image, *image_snapshot).success &&
        restored_image.data().color == image_data.color &&
        restored_image.data().opacity == image_data.opacity &&
        restored_image.data().texture_ref.uuid == image_data.texture_ref.uuid &&
        restored_image.data().maintain_aspect == image_data.maintain_aspect &&
        estimate_memory_bytes(*image_snapshot) >=
            sizeof(UIImageSnapshot) + image_data.texture_ref.uuid.capacity(),
        "Image snapshot roundtrip failed");
    UIImageSnapshot invalid_image;
    invalid_image.data.opacity = 2.0f;
    passed &= require(!validate_component_snapshot(invalid_image).success,
        "Invalid Image opacity was accepted");
    UIRectComponent rect;
    auto rect_data = rect.data();
    rect_data.anchor_min = {0.1f, 0.2f};
    rect_data.minimum_size = {24.0f, 12.0f};
    passed &= require(rect.set_data(rect_data) && rect.layout_dirty() &&
        rect.layout_generation() > 1, "Rect data did not advance layout generation");
    auto rect_snapshot = capture_component_snapshot(rect);
    UIRectComponent restored_rect;
    passed &= require(rect_snapshot &&
        validate_component_snapshot(*rect_snapshot).success &&
        restore_component_snapshot(restored_rect, *rect_snapshot).success &&
        restored_rect.data().anchor_min == rect_data.anchor_min &&
        restored_rect.data().minimum_size == rect_data.minimum_size,
        "Rect snapshot roundtrip lost persistent data");
    UIRectSnapshot invalid_rect;
    invalid_rect.data.anchor_min.x = 2.0f;
    passed &= require(!validate_component_snapshot(invalid_rect).success,
        "Invalid Rect anchors were accepted");
    UICanvasComponent canvas;
    auto canvas_data = canvas.data();
    canvas_data.reference_resolution = {1600.0f, 900.0f};
    canvas_data.sort_order = -3;
    passed &= require(canvas.set_data(canvas_data), "Valid Canvas data was rejected");
    auto canvas_snapshot = capture_component_snapshot(canvas);
    passed &= require(canvas_snapshot &&
        component_type(*canvas_snapshot) == ComponentType::UICanvas &&
        validate_component_snapshot(*canvas_snapshot).success,
        "Canvas snapshot capture failed");
    UICanvasComponent restored_canvas;
    passed &= require(canvas_snapshot &&
        restore_component_snapshot(restored_canvas, *canvas_snapshot).success &&
        restored_canvas.data().reference_resolution.x == 1600.0f &&
        restored_canvas.data().sort_order == -3,
        "Canvas snapshot restore lost data");
    auto invalid_canvas = UICanvasSnapshot{};
    invalid_canvas.data_version = 3;
    passed &= require(!validate_component_snapshot(invalid_canvas).success,
        "Future Canvas data version was accepted");
    static_assert(!std::is_pointer_v<BehaviorSnapshot>);
    static_assert(!std::is_pointer_v<ScriptSnapshot>);
    static_assert(std::is_same_v<decltype(ModelSnapshot::model_ref), AssetHandle>);
    static_assert(std::is_same_v<decltype(MeshRendererSnapshot::mesh_ref), AssetHandle>);
    static_assert(std::is_same_v<decltype(MeshRendererSnapshot::material_ref), AssetHandle>);

    CameraComponent camera(70.0f, 0.25f, 1500.0f);
    auto camera_snapshot = capture_component_snapshot(camera);
    passed &= require(camera_snapshot &&
        validate_component_snapshot(*camera_snapshot).success,
        "Camera snapshot capture or validation failed");
    camera.set_field_of_view_degrees(30.0f);
    camera.set_near_plane(1.0f);
    camera.set_far_plane(10.0f);
    passed &= require(restore_component_snapshot(camera, *camera_snapshot).success &&
        camera.field_of_view_degrees() == 70.0f &&
        camera.near_plane() == 0.25f && camera.far_plane() == 1500.0f,
        "Camera snapshot did not restore identical serialized values");

    DirectionalLightComponent light(
        {0.2f, 0.4f, 0.8f}, 3.0f, false, 0.75f, 0.002f, 0.04f,
        250.0f, 4096);
    auto light_snapshot = capture_component_snapshot(light);
    light.set_color({1.0f, 1.0f, 1.0f});
    light.set_intensity(1.0f);
    passed &= require(light_snapshot &&
        restore_component_snapshot(light, *light_snapshot).success &&
        light.color() == glm::vec3(0.2f, 0.4f, 0.8f) &&
        light.intensity() == 3.0f && !light.cast_shadows() &&
        light.shadow_strength() == 0.75f && light.shadow_bias() == 0.002f &&
        light.shadow_normal_bias() == 0.04f &&
        light.shadow_distance() == 250.0f &&
        light.shadow_resolution() == 4096,
        "Light snapshot did not restore identical serialized values");

    MeshRef mesh;
    mesh.handle = AssetHandle{"missing-mesh-uuid"};
    MaterialRef material;
    material.handle = AssetHandle{"missing-material-uuid"};
    Material inline_material;
    inline_material.texture_slot = "missing-texture-uuid";
    MeshRendererComponent renderer(mesh, material, inline_material);
    auto renderer_snapshot = capture_component_snapshot(renderer);
    renderer.mesh().handle = {};
    renderer.material_ref().handle = {};
    passed &= require(renderer_snapshot &&
        restore_component_snapshot(renderer, *renderer_snapshot).success &&
        renderer.mesh().handle.uuid == "missing-mesh-uuid" &&
        renderer.material_ref().handle.uuid == "missing-material-uuid" &&
        renderer.mesh().asset == nullptr &&
        renderer.material_ref().asset == nullptr,
        "Missing Mesh/Material UUID identity was not preserved safely");

    ModelComponent model(AssetHandle{"missing-model-uuid"}, nullptr);
    auto model_snapshot = capture_component_snapshot(model);
    model.set_model_ref({});
    passed &= require(model_snapshot &&
        restore_component_snapshot(model, *model_snapshot).success &&
        model.model_ref().uuid == "missing-model-uuid" &&
        model.runtime_instance() == nullptr,
        "Missing Model UUID identity was not preserved safely");

    BehaviorComponent behavior(
        BehaviorTypeId{"game.behavior.spinner"}, false,
        {{"clockwise", true}, {"speed", 2.5f},
         {"axis", glm::vec3(0.0f, 1.0f, 0.0f)},
         {"target", GameObjectId::from_string("behavior-target")},
         {"material", BehaviorAssetUuid{"missing-material-uuid"}}}, 25);
    behavior.resolve_runtime_type(true);
    auto behavior_snapshot = capture_component_snapshot(behavior);
    auto behavior_clone = behavior.clone();
    auto* cloned_behavior = dynamic_cast<BehaviorComponent*>(behavior_clone.get());
    passed &= require(behavior_snapshot && cloned_behavior &&
            cloned_behavior->behavior_type_id() == behavior.behavior_type_id() &&
            cloned_behavior->serialized_properties().size() == 5 &&
            cloned_behavior->runtime_instance_generation() == 0 &&
            cloned_behavior->missing_type(),
        "Behavior clone did not preserve configuration or reset Runtime state");
    BehaviorComponent restored;
    passed &= require(restore_component_snapshot(restored, *behavior_snapshot).success &&
            restored.behavior_type_id().value == "game.behavior.spinner" &&
            !restored.enabled() && restored.execution_order() == 25 &&
            restored.serialized_properties().size() == 5 &&
            restored.missing_type(),
        "Behavior snapshot did not restore persistent Missing Type data");

    ScriptComponent script(
        "missing-script-asset-uuid", "game.Player", false,
        {{"speed", 3.0f}, {"target", GameObjectId::from_string("player")}});
    script.set_runtime_status(ScriptRuntimeState::Failed, "compile failed");
    auto script_snapshot = capture_component_snapshot(script);
    ScriptComponent restored_script;
    passed &= require(script_snapshot &&
            validate_component_snapshot(*script_snapshot).success &&
            restore_component_snapshot(restored_script, *script_snapshot).success &&
            restored_script.script_asset_uuid() == "missing-script-asset-uuid" &&
            restored_script.script_type_id() == "game.Player" &&
            !restored_script.enabled() &&
            restored_script.serialized_properties().size() == 2 &&
            restored_script.runtime_state() == ScriptRuntimeState::Unloaded &&
            restored_script.runtime_diagnostic().empty(),
        "Script snapshot did not preserve identity/properties or leaked Runtime state");

    ComponentSnapshot invalid_version = CameraSnapshot{};
    std::get<CameraSnapshot>(invalid_version).version =
        kComponentSnapshotVersion + 1;
    passed &= require(!validate_component_snapshot(invalid_version).success,
        "Unsupported component snapshot version was accepted");
    ComponentSnapshot corrupt = DirectionalLightSnapshot{};
    std::get<DirectionalLightSnapshot>(corrupt).intensity =
        std::numeric_limits<float>::quiet_NaN();
    passed &= require(!validate_component_snapshot(corrupt).success,
        "Corrupt component snapshot was accepted");

    BoxColliderComponent box;
    passed &= require(box.set_center({1.0f, -2.0f, 3.0f}) &&
            box.set_size({2.0f, 4.0f, 6.0f}) && box.set_layer(7),
        "Valid Box Collider values were rejected");
    auto box_snapshot = capture_component_snapshot(box);
    auto box_clone = box.clone();
    auto* cloned_box = dynamic_cast<BoxColliderComponent*>(box_clone.get());
    passed &= require(box_snapshot && cloned_box &&
            cloned_box->size() == box.size() &&
            cloned_box->center() == box.center(),
        "Box Collider snapshot/clone lost persistent values");
    BoxColliderComponent restored_box;
    passed &= require(restore_component_snapshot(restored_box, *box_snapshot).success &&
            restored_box.size() == glm::vec3(2.0f, 4.0f, 6.0f) &&
            restored_box.layer() == 7,
        "Box Collider snapshot failed to restore");
    SphereColliderComponent sphere;
    passed &= require(sphere.set_radius(0.75f) &&
            !sphere.set_radius(0.0f) &&
            !sphere.set_radius(std::numeric_limits<float>::infinity()),
        "Sphere Collider accepted invalid radius");
    auto sphere_snapshot = capture_component_snapshot(sphere);
    SphereColliderComponent restored_sphere;
    passed &= require(sphere_snapshot &&
            restore_component_snapshot(restored_sphere, *sphere_snapshot).success &&
            restored_sphere.radius() == 0.75f,
        "Sphere Collider snapshot failed to restore");
    passed &= require(box.set_friction(0.8f) && box.set_restitution(0.6f) &&
        !box.set_friction(-0.1f) && !box.set_restitution(1.1f),
        "Collider friction/restitution validation failed");
    auto material_snapshot = capture_component_snapshot(box);
    BoxColliderComponent restored_material;
    passed &= require(material_snapshot &&
        restore_component_snapshot(restored_material, *material_snapshot).success &&
        restored_material.friction() == 0.8f &&
        restored_material.restitution() == 0.6f,
        "Collider physical material snapshot lost data");
    ComponentSnapshot bad_box = BoxColliderSnapshot{};
    std::get<BoxColliderSnapshot>(bad_box).size.x =
        std::numeric_limits<float>::quiet_NaN();
    passed &= require(!validate_component_snapshot(bad_box).success &&
            !restore_component_snapshot(box, bad_box).success &&
            box.size() == glm::vec3(2.0f, 4.0f, 6.0f),
        "Invalid Collider snapshot partially restored");
    const auto half = box_world_half_extents({2.0f, 4.0f, 6.0f},
        {-2.0f, 3.0f, -4.0f});
    const auto scaled_radius = sphere_world_radius(0.75f,
        {-2.0f, 3.0f, -4.0f});
    passed &= require(half && *half == glm::vec3(2.0f, 6.0f, 12.0f) &&
            scaled_radius && *scaled_radius == 3.0f &&
            !box_world_half_extents({0.0f, 1.0f, 1.0f}, glm::vec3(1.0f)),
        "Mirrored or non-uniform Collider scale rule is incorrect");

    RigidbodyComponent body;
    passed &= require(body.set_mass(2.5f) &&
            body.set_motion_type(RigidbodyMotionType::Kinematic) &&
            body.set_initial_linear_velocity({1.0f, 2.0f, 3.0f}) &&
            !body.set_mass(0.0f) &&
            !body.set_angular_damping(std::numeric_limits<float>::infinity()),
        "Rigidbody validation rejected valid or accepted invalid values");
    passed &= require(body.set_interpolation(RigidbodyInterpolation::Interpolate) &&
        body.set_collision_detection(RigidbodyCollisionDetection::Continuous) &&
        body.set_max_linear_velocity(12.0f) &&
        body.set_max_angular_velocity(6.0f) &&
        !body.set_max_linear_velocity(0.0f),
        "Rigidbody stability option validation failed");
    body.set_allow_sleep(false);
    body.set_runtime_sleeping(true);
    auto body_snapshot = capture_component_snapshot(body);
    RigidbodyComponent restored_body;
    passed &= require(body_snapshot &&
            restore_component_snapshot(restored_body, *body_snapshot).success &&
            restored_body.mass() == 2.5f &&
            restored_body.motion_type() == RigidbodyMotionType::Kinematic &&
            restored_body.initial_linear_velocity() == glm::vec3(1.0f, 2.0f, 3.0f) &&
            !restored_body.allow_sleep() && !restored_body.is_sleeping() &&
            restored_body.interpolation() == RigidbodyInterpolation::Interpolate &&
            restored_body.collision_detection() == RigidbodyCollisionDetection::Continuous &&
            restored_body.max_linear_velocity() == 12.0f &&
            restored_body.max_angular_velocity() == 6.0f,
        "Rigidbody snapshot did not restore persistent values");
    auto bad_body = ComponentSnapshot{RigidbodySnapshot{}};
    std::get<RigidbodySnapshot>(bad_body).mass =
        std::numeric_limits<float>::quiet_NaN();
    passed &= require(!validate_component_snapshot(bad_body).success &&
            !restore_component_snapshot(restored_body, bad_body).success &&
            restored_body.mass() == 2.5f,
        "Invalid Rigidbody snapshot partially restored");

    const float unchanged_intensity = light.intensity();
    passed &= require(!restore_component_snapshot(light, *camera_snapshot).success &&
        light.intensity() == unchanged_intensity,
        "Mismatched snapshot partially modified the component");
    passed &= require(estimate_memory_bytes(*renderer_snapshot) >=
        sizeof(ComponentSnapshot) + std::string("missing-mesh-uuid").size() +
        std::string("missing-material-uuid").size(),
        "Component snapshot memory estimate omitted UUID storage");

    return passed ? 0 : 1;
}
