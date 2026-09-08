#include "MeshAsset.h"

#include <utility>

namespace {
Aabb primitive_bounds(PrimitiveMeshType type) {
    Aabb bounds = Aabb::invalid();
    for (const Vertex& vertex : PrimitiveMeshFactory::create(type).vertices)
        bounds.expand(glm::vec3(
            vertex.position[0], vertex.position[1], vertex.position[2]));
    return bounds;
}
}

MeshAsset::MeshAsset(std::string id, std::string name, PrimitiveMeshType primitive_type)
    : handle_{std::move(id)},
      name_(std::move(name)),
      primitive_type_(primitive_type),
      local_bounds_(primitive_bounds(primitive_type)) {}

MeshAsset::MeshAsset(std::string name, PrimitiveMeshType primitive_type)
    : handle_{},
      name_(std::move(name)),
      primitive_type_(primitive_type),
      local_bounds_(primitive_bounds(primitive_type)) {}

MeshAsset::~MeshAsset() {
    destroy_gpu_resources();
}

void MeshAsset::create_gpu_resources(VkPhysicalDevice physical_device, VkDevice device) {
    MeshData mesh_data = PrimitiveMeshFactory::create(primitive_type_);

    mesh_ = std::make_unique<VulkanMesh>();
    mesh_->create(
        physical_device,
        device,
        mesh_data.vertices,
        mesh_data.indices);
}

void MeshAsset::destroy_gpu_resources() {
    if (mesh_) {
        mesh_->destroy();
        mesh_.reset();
    }
}
