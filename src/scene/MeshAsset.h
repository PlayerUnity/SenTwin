#pragma once

#include "../PrimitiveMeshFactory.h"
#include "../VulkanCommon.h"
#include "../VulkanMesh.h"

#include <memory>
#include <string>

class MeshAsset {
public:
    MeshAsset(std::string name, PrimitiveMeshType primitive_type);
    ~MeshAsset();

    const std::string& name() const { return name_; }
    PrimitiveMeshType primitive_type() const { return primitive_type_; }
    VulkanMesh* vulkan_mesh() const { return mesh_.get(); }

    void create_gpu_resources(VkPhysicalDevice physical_device, VkDevice device);
    void destroy_gpu_resources();

private:
    std::string name_;
    PrimitiveMeshType primitive_type_ = PrimitiveMeshType::Cube;
    std::unique_ptr<VulkanMesh> mesh_;
};

struct MeshRef {
    std::shared_ptr<MeshAsset> asset;
};
