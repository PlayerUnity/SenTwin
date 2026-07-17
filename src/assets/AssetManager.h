#pragma once

#include "../PrimitiveMeshFactory.h"
#include "../VulkanCommon.h"
#include "MaterialAsset.h"
#include "../scene/MeshAsset.h"

#include <map>
#include <memory>
#include <string>

class AssetManager {
public:
    void init(VkPhysicalDevice physical_device, VkDevice device);
    void cleanup();

    std::shared_ptr<MeshAsset> get_or_create_primitive_mesh(PrimitiveMeshType type);
    std::shared_ptr<MaterialAsset> create_material_asset(
        const std::string& name,
        const Material& material = Material{});
    std::shared_ptr<MaterialAsset> material_asset(const std::string& id) const;

private:
    std::string primitive_mesh_name(PrimitiveMeshType type) const;
    std::string primitive_mesh_id(PrimitiveMeshType type) const;

private:
    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    std::map<PrimitiveMeshType, std::shared_ptr<MeshAsset>> primitive_meshes_;
    std::map<std::string, std::shared_ptr<MaterialAsset>> material_assets_;
};
