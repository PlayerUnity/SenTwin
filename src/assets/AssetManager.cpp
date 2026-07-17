#include "AssetManager.h"

#include "AssetUuid.h"
#include "../core/Log.h"

#include <stdexcept>

void AssetManager::init(VkPhysicalDevice physical_device, VkDevice device) {
    physical_device_ = physical_device;
    device_ = device;
}

void AssetManager::cleanup() {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }

    for (auto& [type, mesh] : primitive_meshes_) {
        (void)type;
        if (mesh) {
            mesh->destroy_gpu_resources();
        }
    }

    primitive_meshes_.clear();
    material_assets_.clear();
    physical_device_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
}

std::shared_ptr<MeshAsset> AssetManager::get_or_create_primitive_mesh(PrimitiveMeshType type) {
    auto found = primitive_meshes_.find(type);
    if (found != primitive_meshes_.end()) {
        return found->second;
    }

    if (physical_device_ == VK_NULL_HANDLE || device_ == VK_NULL_HANDLE) {
        throw std::runtime_error("AssetManager cannot create mesh before Vulkan device is set");
    }

    auto mesh = std::make_shared<MeshAsset>(
        primitive_mesh_id(type),
        primitive_mesh_name(type),
        type);
    mesh->create_gpu_resources(physical_device_, device_);

    primitive_meshes_[type] = mesh;
    NEXUS_INFO("MeshAsset created: {}", mesh->name());
    return mesh;
}

std::shared_ptr<MaterialAsset> AssetManager::create_material_asset(
    const std::string& name,
    const Material& material) {
    const std::string id = generate_asset_uuid();

    auto asset = std::make_shared<MaterialAsset>();
    asset->handle.uuid = id;
    asset->name = name;
    asset->material = material;

    material_assets_[id] = asset;
    NEXUS_INFO("MaterialAsset created: {}", asset->name);
    return asset;
}

std::shared_ptr<MaterialAsset> AssetManager::material_asset(const std::string& id) const {
    auto found = material_assets_.find(id);
    if (found == material_assets_.end()) {
        return nullptr;
    }

    return found->second;
}

std::string AssetManager::primitive_mesh_name(PrimitiveMeshType type) const {
    switch (type) {
    case PrimitiveMeshType::Triangle:
        return "Primitive Triangle Mesh";
    case PrimitiveMeshType::Quad:
        return "Primitive Quad Mesh";
    case PrimitiveMeshType::Cube:
        return "Primitive Cube Mesh";
    }

    return "Primitive Mesh";
}

std::string AssetManager::primitive_mesh_id(PrimitiveMeshType type) const {
    switch (type) {
    case PrimitiveMeshType::Triangle:
        return "mesh:primitive:triangle";
    case PrimitiveMeshType::Quad:
        return "mesh:primitive:quad";
    case PrimitiveMeshType::Cube:
        return "mesh:primitive:cube";
    }

    return "mesh:primitive:unknown";
}
