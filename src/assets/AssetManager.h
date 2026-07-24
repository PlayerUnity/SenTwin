#pragma once

#include "../PrimitiveMeshFactory.h"
#include "../VulkanCommon.h"
#include "MaterialAsset.h"
#include "registry/AssetRegistry.h"
#include "registry/AssetRegistryDiff.h"
#include "artifact/PersistentArtifactRegistry.h"
#include "../scene/MeshAsset.h"

#include <map>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

class AssetManager {
public:
    void init(VkPhysicalDevice physical_device, VkDevice device);
    void cleanup();

    std::shared_ptr<MeshAsset> get_or_create_primitive_mesh(PrimitiveMeshType type);
    std::shared_ptr<MeshAsset> mesh_asset(const std::string& id);
    std::shared_ptr<MaterialAsset> create_material_asset(
        const std::string& name,
        const Material& material = Material{});
    std::shared_ptr<MaterialAsset> register_material_asset(const MaterialAsset& asset);
    std::shared_ptr<MaterialAsset> material_asset(const std::string& id);
    std::shared_ptr<MaterialAsset> loaded_material_asset(const std::string& id) const;
    std::shared_ptr<MaterialAsset> default_material_asset();
    void reload_material_assets();
    const nexus::assets::AssetRegistry& asset_registry() const;
    const nexus::assets::AssetRegistry& artifact_registry() const;
    const nexus::assets::PersistentArtifactRegistry&
        persistent_artifact_registry() const;
    const std::vector<nexus::assets::AssetRegistryChange>&
        last_asset_registry_changes() const;

private:
    std::string primitive_mesh_name(PrimitiveMeshType type) const;
    std::string primitive_mesh_id(PrimitiveMeshType type) const;
    void refresh_asset_registry(const std::filesystem::path& asset_root);
    void refresh_artifact_registry(const std::filesystem::path& artifact_root);
    void load_registered_material_assets(const std::filesystem::path& asset_root);

private:
    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    std::map<PrimitiveMeshType, std::shared_ptr<MeshAsset>> primitive_meshes_;
    std::map<std::string, std::shared_ptr<MaterialAsset>> material_assets_;
    nexus::assets::AssetRegistry asset_registry_;
    nexus::assets::AssetRegistry artifact_registry_;
    nexus::assets::PersistentArtifactRegistry persistent_artifact_registry_;
    std::vector<nexus::assets::AssetRegistryChange> last_asset_registry_changes_;
};
