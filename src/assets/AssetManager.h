#pragma once

#include "MaterialAsset.h"
#include "registry/AssetRegistry.h"
#include "registry/AssetRegistryDiff.h"
#include "artifact/PersistentArtifactRegistry.h"
#include "import/ModelAssetDeletionService.h"
#include "CpuAssetCache.h"
#include "../core/ProjectContext.h"
#include "RuntimeAssetRegistrySnapshot.h"

#include <map>
#include <atomic>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

enum class PrimitiveMeshType;
class MeshAsset;

class AssetManager {
public:
    void init(const nexus::core::ProjectContext& project_context);
    void begin_init(const nexus::core::ProjectContext& project_context);
    void initialize_asset_registry();
    void initialize_artifact_registry();
    void cleanup();
    // Cold runtime initialization only. No scan, .meta creation, repair,
    // import, registry save or filesystem mutation.
    bool install_runtime_registry_snapshot(
        const nexus::core::ProjectContext& project_context,
        nexus::assets::RuntimeAssetRegistrySnapshot snapshot,
        std::string* error = nullptr);

    std::shared_ptr<MeshAsset> get_or_create_primitive_mesh(PrimitiveMeshType type);
    std::shared_ptr<MeshAsset> mesh_asset(const std::string& id);
    bool is_builtin_primitive_mesh_id(const std::string& id) const;
    std::shared_ptr<MaterialAsset> create_material_asset(
        const std::string& name,
        const Material& material = Material{});
    std::shared_ptr<MaterialAsset> register_material_asset(const MaterialAsset& asset);
    std::shared_ptr<MaterialAsset> material_asset(const std::string& id);
    std::shared_ptr<MaterialAsset> loaded_material_asset(const std::string& id) const;
    std::shared_ptr<MaterialAsset> default_material_asset();
    void reload_material_assets(bool refresh_registries = true);
    const nexus::assets::AssetRegistry& asset_registry() const;
    const nexus::assets::AssetRegistry& artifact_registry() const;
    const nexus::assets::PersistentArtifactRegistry&
        persistent_artifact_registry() const;
    const std::vector<nexus::assets::AssetRegistryChange>&
        last_asset_registry_changes() const;
    const std::vector<nexus::assets::AssetRegistryChange>&
        last_artifact_registry_changes() const;
    std::shared_ptr<nexus::assets::ModelAsset> load_cpu_model_asset(
        const std::filesystem::path& artifact_path,
        nexus::assets::ArtifactLoadStatistics* statistics = nullptr,
        bool* cache_hit = nullptr,
        std::string* error = nullptr);
    std::shared_ptr<nexus::assets::MeshAsset> load_cpu_mesh_asset(
        const std::filesystem::path& artifact_path,
        nexus::assets::ArtifactLoadStatistics* statistics = nullptr,
        bool* cache_hit = nullptr,
        std::string* error = nullptr);
    void invalidate_cpu_asset(const std::string& asset_uuid);
    void apply_model_delete_result(
        const std::filesystem::path& source_path,
        const nexus::assets::ModelAssetDeletionResult& result);
    bool apply_project_asset_created_or_modified(
        const std::filesystem::path& path,
        std::string* error = nullptr);
    bool apply_project_asset_deleted(
        const std::filesystem::path& path);
    bool apply_project_asset_moved(
        const std::filesystem::path& source,
        const std::filesystem::path& destination,
        std::string* error = nullptr);
    bool apply_model_import_completed(
        const nexus::assets::ModelSourceMeta& source_meta,
        std::string* error = nullptr);
    bool apply_script_compilation_completed(
        const std::string& project_uuid,
        std::uint64_t compile_generation,
        const std::filesystem::path& assembly_path,
        std::string* error = nullptr);
    nexus::assets::CpuAssetCacheStatistics cpu_asset_cache_statistics() const;
    bool cpu_artifact_key(
        const std::filesystem::path& artifact_path,
        nexus::assets::AssetType expected_type,
        nexus::assets::CpuAssetCacheKey& key,
        std::string* error = nullptr);
    uint64_t artifact_registry_generation() const;
    std::optional<std::filesystem::path> reference_source_path(
        const std::string& asset_uuid) const;
    std::optional<std::string> model_artifact_uuid_for_source(
        const std::filesystem::path& source_path) const;
    nexus::assets::CpuAssetCache& cpu_asset_cache();
    const nexus::core::ProjectContext& project_context() const {
        return project_context_;
    }

private:
    std::string primitive_mesh_name(PrimitiveMeshType type) const;
    std::string primitive_mesh_id(PrimitiveMeshType type) const;
    void refresh_asset_registry(const std::filesystem::path& asset_root);
    void refresh_artifact_registry(const std::filesystem::path& artifact_root,
        bool allow_cached_dependencies = false);
    void load_registered_material_assets(const std::filesystem::path& asset_root);

private:
    std::map<PrimitiveMeshType, std::shared_ptr<MeshAsset>> primitive_meshes_;
    std::map<std::string, std::shared_ptr<MaterialAsset>> material_assets_;
    nexus::assets::AssetRegistry asset_registry_;
    nexus::assets::AssetRegistry artifact_registry_;
    nexus::assets::PersistentArtifactRegistry persistent_artifact_registry_;
    std::vector<nexus::assets::AssetRegistryChange> last_asset_registry_changes_;
    std::vector<nexus::assets::AssetRegistryChange>
        last_artifact_registry_changes_;
    nexus::assets::CpuAssetCache cpu_asset_cache_;
    std::atomic_uint64_t artifact_registry_generation_{0};
    nexus::core::ProjectContext project_context_;
    bool runtime_registry_read_only_ = false;
};
