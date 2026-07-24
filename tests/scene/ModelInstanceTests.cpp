#include "../../src/scene/ModelInstance.h"
#include "../../src/scene/Frustum.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <iostream>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

bool near(float left, float right) {
    return std::abs(left - right) < 0.001f;
}

} // namespace

int main() {
    const glm::mat4 test_view = glm::lookAt(
        glm::vec3(0.0f, 0.0f, 5.0f),
        glm::vec3(0.0f),
        glm::vec3(0.0f, 1.0f, 0.0f));
    glm::mat4 test_projection = glm::perspective(
        glm::radians(60.0f), 1.0f, 0.1f, 100.0f);
    test_projection[1][1] *= -1.0f;
    const Frustum test_frustum =
        Frustum::from_view_projection(test_projection * test_view);
    bool passed = true;
    passed &= require(
        test_frustum.intersects(
            Aabb(glm::vec3(-1.0f), glm::vec3(1.0f))),
        "Frustum rejected a visible AABB");
    passed &= require(
        !test_frustum.intersects(
            Aabb(glm::vec3(100.0f), glm::vec3(101.0f))),
        "Frustum accepted an AABB outside the view");

    using namespace nexus::assets;
    auto model = std::make_shared<ModelAsset>();
    model->handle.uuid = "model-instance-test";
    model->name = "Factory";
    model->root_node = 0;
    model->bounds = Aabb(glm::vec3(0.0f), glm::vec3(1.0f));
    model->mesh_refs = {AssetHandle{"mesh-a"}, AssetHandle{"mesh-b"}};

    ModelNode root;
    root.name = "FactoryRoot";
    root.children = {1};
    root.source_node_path = "FactoryRoot";
    root.local_transform = glm::translate(glm::mat4(1.0f), glm::vec3(1, 0, 0));
    ModelNode machine;
    machine.name = "Machine";
    machine.parent_index = 0;
    machine.children = {2};
    machine.mesh_refs = model->mesh_refs;
    machine.source_node_path = "FactoryRoot/Machine";
    machine.local_transform = glm::translate(glm::mat4(1.0f), glm::vec3(0, 2, 0));
    ModelNode part;
    part.name = "Part";
    part.parent_index = 1;
    part.source_node_path = "FactoryRoot/Machine/Part";
    part.local_transform = glm::translate(glm::mat4(1.0f), glm::vec3(0, 0, 3));
    model->nodes = {root, machine, part};

    ModelInstanceCreateInfo create_info;
    create_info.model = model;
    create_info.transform.position = glm::vec3(10, 0, 0);
    create_info.gpu_meshes.emplace(
        "mesh-a", std::make_shared<nexus::rhi::vulkan::GpuMesh>());
    create_info.gpu_meshes.emplace(
        "mesh-b", std::make_shared<nexus::rhi::vulkan::GpuMesh>());
    auto material = std::make_shared<MaterialAsset>();
    material->handle.uuid = "material-a";
    material->base_color = glm::vec4(0.8f, 0.1f, 0.2f, 0.6f);
    material->metallic = 0.7f;
    material->roughness = 0.25f;
    material->alpha_mode = AlphaMode::Blend;
    material->double_sided = true;
    create_info.materials.push_back(material);

    std::string error;
    std::unique_ptr<ModelInstance> instance =
        ModelInstance::create(std::move(create_info), &error);
    if (!require(instance != nullptr, error.c_str())) return 1;

    passed &= require(instance->nodes().size() == 3,
        "ModelInstance did not preserve all nodes");
    passed &= require(instance->nodes()[1].name == "Machine" &&
        instance->nodes()[1].parent_index == 0 &&
        instance->nodes()[1].children == std::vector<uint32_t>{2},
        "ModelInstance did not preserve node hierarchy or names");
    passed &= require(instance->nodes()[1].meshes.size() == 2,
        "ModelInstance node did not retain multiple Mesh bindings");
    const ModelInstanceMaterial& instance_material =
        instance->material(AssetHandle{"material-a"});
    passed &= require(
        near(instance_material.base_color.r, 0.8f) &&
        near(instance_material.base_color.a, 0.6f) &&
        near(instance_material.metallic, 0.7f) &&
        near(instance_material.roughness, 0.25f) &&
        instance_material.alpha_mode == AlphaMode::Blend &&
        instance_material.double_sided,
        "ModelInstance did not preserve imported basic material semantics");

    const glm::vec3 root_position = glm::vec3(instance->nodes()[0].world_transform[3]);
    const glm::vec3 machine_position = glm::vec3(instance->nodes()[1].world_transform[3]);
    const glm::vec3 part_position = glm::vec3(instance->nodes()[2].world_transform[3]);
    passed &= require(near(root_position.x, 11.0f),
        "Instance transform was not applied to root node");
    passed &= require(near(machine_position.x, 11.0f) && near(machine_position.y, 2.0f),
        "Parent and local transforms were not accumulated");
    passed &= require(near(part_position.x, 11.0f) &&
        near(part_position.y, 2.0f) && near(part_position.z, 3.0f),
        "Nested node world transform is incorrect");
    return passed ? 0 : 1;
}
