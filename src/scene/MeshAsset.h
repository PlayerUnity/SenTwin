#pragma once

#include "../assets/AssetHandle.h"
#include "../PrimitiveMeshFactory.h"
#include "../VulkanCommon.h"
#include "../VulkanMesh.h"
#include "../assets/core/AssetBounds.h"

#include <memory>
#include <string>

class MeshAsset {
public:
    MeshAsset(std::string id, std::string name, PrimitiveMeshType primitive_type);
    MeshAsset(std::string name, PrimitiveMeshType primitive_type);
    ~MeshAsset();

    const AssetHandle& handle() const { return handle_; }
    const std::string& name() const { return name_; }
    PrimitiveMeshType primitive_type() const { return primitive_type_; }
    VulkanMesh* vulkan_mesh() const { return mesh_.get(); }
    const Aabb& local_bounds() const { return local_bounds_; }

    void create_gpu_resources(VkPhysicalDevice physical_device, VkDevice device);
    void destroy_gpu_resources();

private:
    AssetHandle handle_;
    std::string name_;
    PrimitiveMeshType primitive_type_ = PrimitiveMeshType::Cube;
    std::unique_ptr<VulkanMesh> mesh_;
    Aabb local_bounds_ = Aabb::invalid();
};

struct MeshRef {
    AssetHandle handle;
    std::shared_ptr<MeshAsset> asset;
};
