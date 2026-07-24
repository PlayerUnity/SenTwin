#include "AssetManager.h"

#include "AssetUuid.h"
#include "MaterialAssetSerializer.h"
#include "registry/AssetRegistryScanner.h"
#include "registry/ArtifactRegistryScanner.h"
#include "../core/Log.h"

#include <stdexcept>
#include <set>

namespace {

constexpr const char* kDefaultMaterialUuid = "material:default";

} // namespace

void AssetManager::init(VkPhysicalDevice physical_device, VkDevice device) {
    physical_device_ = physical_device;
    device_ = device;
    default_material_asset();
    reload_material_assets();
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
    asset_registry_.clear();
    artifact_registry_.clear();
    persistent_artifact_registry_ = {};
    last_asset_registry_changes_.clear();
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

std::shared_ptr<MeshAsset> AssetManager::mesh_asset(const std::string& id) {
    for (PrimitiveMeshType type : {
             PrimitiveMeshType::Triangle,
             PrimitiveMeshType::Quad,
             PrimitiveMeshType::Cube}) {
        if (primitive_mesh_id(type) == id) {
            return get_or_create_primitive_mesh(type);
        }
    }

    NEXUS_WARN("MeshAsset not found: {}", id);
    return nullptr;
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

std::shared_ptr<MaterialAsset> AssetManager::register_material_asset(
    const MaterialAsset& asset) {
    if (asset.handle.uuid.empty()) {
        NEXUS_ERROR("Cannot register MaterialAsset with an empty uuid");
        return nullptr;
    }
    if (asset.handle.uuid == kDefaultMaterialUuid) {
        NEXUS_WARN("Material uuid '{}' is reserved for the built-in Default Material",
            kDefaultMaterialUuid);
        return default_material_asset();
    }

    auto found = material_assets_.find(asset.handle.uuid);
    if (found != material_assets_.end() && found->second) {
        *found->second = asset;
        return found->second;
    }

    auto registered_asset = std::make_shared<MaterialAsset>(asset);
    material_assets_[asset.handle.uuid] = registered_asset;
    return registered_asset;
}

std::shared_ptr<MaterialAsset> AssetManager::material_asset(const std::string& id) {
    auto found = material_assets_.find(id);
    if (found != material_assets_.end()) {
        return found->second;
    }

    reload_material_assets();
    found = material_assets_.find(id);
    if (found != material_assets_.end()) {
        return found->second;
    }

    NEXUS_WARN("MaterialAsset not found: {}", id);
    return nullptr;
}

std::shared_ptr<MaterialAsset> AssetManager::loaded_material_asset(
    const std::string& id) const {
    const auto found = material_assets_.find(id);
    return found == material_assets_.end() ? nullptr : found->second;
}

std::shared_ptr<MaterialAsset> AssetManager::default_material_asset() {
    auto found = material_assets_.find(kDefaultMaterialUuid);
    if (found != material_assets_.end() && found->second) {
        return found->second;
    }

    auto asset = std::make_shared<MaterialAsset>();
    asset->handle.uuid = kDefaultMaterialUuid;
    asset->name = "Default Material";
    asset->material = Material{};
    material_assets_[asset->handle.uuid] = asset;
    return asset;
}

void AssetManager::reload_material_assets() {
    std::shared_ptr<MaterialAsset> default_asset = default_material_asset();
    material_assets_.clear();
    material_assets_[default_asset->handle.uuid] = std::move(default_asset);
    const std::filesystem::path asset_root = "assets";
    refresh_asset_registry(asset_root);
    refresh_artifact_registry("Library/Artifacts");
    load_registered_material_assets(asset_root);
}

const nexus::assets::AssetRegistry& AssetManager::asset_registry() const {
    return asset_registry_;
}

const nexus::assets::AssetRegistry& AssetManager::artifact_registry() const {
    return artifact_registry_;
}

const nexus::assets::PersistentArtifactRegistry&
AssetManager::persistent_artifact_registry() const {
    return persistent_artifact_registry_;
}

const std::vector<nexus::assets::AssetRegistryChange>&
AssetManager::last_asset_registry_changes() const {
    return last_asset_registry_changes_;
}

void AssetManager::refresh_asset_registry(const std::filesystem::path& asset_root) {
    nexus::assets::AssetRegistryScanResult scan =
        nexus::assets::scan_asset_registry(asset_root);
    for (const nexus::assets::AssetRegistryScanIssue& issue : scan.issues) {
        NEXUS_WARN("{} '{}': {}", issue.code, issue.path.string(), issue.message);
    }
    last_asset_registry_changes_ =
        nexus::assets::diff_asset_registries(asset_registry_, scan.registry);
    for (const nexus::assets::AssetRegistryChange& change : last_asset_registry_changes_) {
        const std::string previous_path = change.previous
            ? change.previous->relative_path.generic_string()
            : std::string{};
        const std::string current_path = change.current
            ? change.current->relative_path.generic_string()
            : std::string{};
        NEXUS_INFO(
            "Asset Registry {}: uuid='{}', previous='{}', current='{}'{}",
            nexus::assets::asset_registry_change_type_name(change.type),
            change.uuid(),
            previous_path,
            current_path,
            change.type == nexus::assets::AssetRegistryChangeType::Moved &&
                    change.content_modified
                ? ", content modified"
                : "");
    }
    asset_registry_ = std::move(scan.registry);
    NEXUS_INFO(
        "Asset Registry scanned '{}': {} files, {} Material candidates, {} registered, {} issues",
        asset_root.string(),
        scan.visited_file_count,
        scan.candidate_asset_count,
        scan.registered_asset_count,
        scan.issues.size());
}

void AssetManager::refresh_artifact_registry(
    const std::filesystem::path& artifact_root) {
    nexus::assets::AssetRegistryScanResult scan =
        nexus::assets::scan_artifact_registry(artifact_root);
    for (const nexus::assets::AssetRegistryScanIssue& issue : scan.issues) {
        NEXUS_WARN("{} '{}': {}", issue.code, issue.path.string(), issue.message);
    }
    artifact_registry_ = std::move(scan.registry);
    std::string persistent_error;
    const std::filesystem::path persistent_path =
        artifact_root.parent_path() / "ArtifactRegistry.nregistry";
    const bool persistent_loaded =
        persistent_artifact_registry_.load(
            persistent_path, &persistent_error);
    if (!persistent_loaded) {
        NEXUS_WARN(
            "Persistent Artifact Registry '{}' is invalid: {}",
            persistent_path.string(),
            persistent_error);
        persistent_error.clear();
    }
    if (!persistent_artifact_registry_.repair_from_disk(
            "assets", artifact_root, &persistent_error)) {
        NEXUS_WARN(
            "Persistent Artifact Registry repair failed: {}",
            persistent_error);
    } else if (!persistent_artifact_registry_.save(
                   persistent_path, &persistent_error)) {
        NEXUS_WARN(
            "Persistent Artifact Registry state update failed: {}",
            persistent_error);
    }
    NEXUS_INFO(
        "Artifact Registry scanned '{}': {} files, {} candidates, {} registered, {} issues",
        artifact_root.string(),
        scan.visited_file_count,
        scan.candidate_asset_count,
        scan.registered_asset_count,
        scan.issues.size());
    NEXUS_INFO(
        "Persistent Artifact Registry loaded '{}': {} entries",
        persistent_path.string(),
        persistent_artifact_registry_.entries().size());
    std::set<std::string> missing_sources;
    size_t missing_artifacts = 0;
    size_t orphaned_artifacts = 0;
    for (const auto& [uuid, entry] :
         persistent_artifact_registry_.entries()) {
        (void)uuid;
        if (entry.state ==
            nexus::assets::ArtifactLifecycleState::SourceMissing)
            missing_sources.insert(entry.source_uuid);
        else if (entry.state ==
                 nexus::assets::ArtifactLifecycleState::ArtifactMissing)
            ++missing_artifacts;
        else if (entry.state ==
                 nexus::assets::ArtifactLifecycleState::Orphaned)
            ++orphaned_artifacts;
    }
    for (const std::string& source_uuid : missing_sources) {
        NEXUS_WARN(
            "Model SourceMissing: source_uuid='{}'; runtime Artifacts "
            "are preserved",
            source_uuid);
    }
    if (missing_artifacts || orphaned_artifacts) {
        NEXUS_WARN(
            "Artifact lifecycle issues: {} missing, {} orphaned",
            missing_artifacts,
            orphaned_artifacts);
    }
}

void AssetManager::load_registered_material_assets(
    const std::filesystem::path& asset_root) {
    for (const nexus::assets::AssetRegistryEntry& entry : asset_registry_.entries()) {
        if (entry.type != nexus::assets::AssetType::Material) {
            continue;
        }
        const std::filesystem::path path = asset_root / entry.relative_path;
        MaterialAsset loaded_asset{};
        std::string load_error;
        if (!MaterialAssetSerializer::load(path, loaded_asset, &load_error)) {
            NEXUS_WARN("Skipped invalid Material asset '{}': {}",
                path.string(), load_error);
            continue;
        }
        register_material_asset(loaded_asset);
    }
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
