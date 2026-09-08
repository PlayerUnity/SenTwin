#include "../../src/scene/ComponentSnapshot.h"
#include "../../src/scene/CameraComponent.h"
#include "../../src/scene/DirectionalLightComponent.h"
#include "../../src/scene/MeshRendererComponent.h"
#include "../../src/scene/ModelComponent.h"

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
    using namespace nexus::scene;
    bool passed = true;

    static_assert(!std::is_pointer_v<TransformSnapshot>);
    static_assert(!std::is_pointer_v<CameraSnapshot>);
    static_assert(!std::is_pointer_v<DirectionalLightSnapshot>);
    static_assert(!std::is_pointer_v<MeshRendererSnapshot>);
    static_assert(!std::is_pointer_v<ModelSnapshot>);
    static_assert(!std::is_pointer_v<ComponentSnapshot>);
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

    DirectionalLightComponent light({0.2f, 0.4f, 0.8f}, 3.0f);
    auto light_snapshot = capture_component_snapshot(light);
    light.set_color({1.0f, 1.0f, 1.0f});
    light.set_intensity(1.0f);
    passed &= require(light_snapshot &&
        restore_component_snapshot(light, *light_snapshot).success &&
        light.color() == glm::vec3(0.2f, 0.4f, 0.8f) &&
        light.intensity() == 3.0f,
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
