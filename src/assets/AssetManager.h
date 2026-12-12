#pragma once

#include "MaterialAsset.h"
#include "MaterialResourceStatus.h"
#include "RegistryDiagnostics.h"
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
#include <set>
#include <future>
#include <chrono>
#include <functional>

namespace sentwin::assets {class RegistryVerificationJob;struct RegistryVerificationResult;struct RegistryVerificationRequest;}
namespace sentwin::assets {struct EnvironmentAsset;}
struct RegistryMaintenanceStatus {
    bool fast_start=false, recovery=false, checking=false, saving=false;
    uint64_t checked=0, parsed=0, committed_last_frame=0;
    uint64_t notification_generation=0;
    double load_ms=0, save_ms=0, first_interactive_ms=0, snapshot_copy_ms=0;
    std::string error;
    sentwin::assets::RegistryVerificationReport verification;
};

enum class PrimitiveMeshType;
class MeshAsset;

class AssetManager {
public:
    ~AssetManager();
    void init(const sentwin::core::ProjectContext& project_context);
    void begin_init(const sentwin::core::ProjectContext& project_context);
    void initialize_asset_registry();
    void initialize_artifact_registry();
    const sentwin::assets::diagnostics::Report& last_registry_diagnostics() const {return registry_diagnostics_;}
    void cleanup();
    void set_registry_operation_token(uint64_t token);
    void set_registry_progress_callback(std::function<void(std::string)> callback) {registry_progress_=std::move(callback);}
    void mark_first_interactive_frame();
    bool request_registry_verification(bool full_repair=false);
    void pump_registry_maintenance(uint64_t operation_token=0);
    void cancel_registry_maintenance();
    const RegistryMaintenanceStatus& registry_maintenance_status() const {return registry_status_;}
    // Cold runtime initialization only. No scan, .meta creation, repair,
    // import, registry save or filesystem mutation.
    bool install_runtime_registry_snapshot(
        const sentwin::core::ProjectContext& project_context,
        sentwin::assets::RuntimeAssetRegistrySnapshot snapshot,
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
    std::vector<std::string> take_material_updates(); // coalesced value publication, not Scene edits
    uint64_t material_content_generation(const std::string& uuid) const;
    uint64_t material_status_generation() const { return material_status_generation_; }
    std::shared_ptr<MaterialAsset> default_material_asset();
    std::shared_ptr<MaterialAsset> missing_material_asset();
    sentwin::assets::MaterialResourceStatus material_status(const std::string& uuid) const;
    void reload_material_assets(bool refresh_registries = true);
    const sentwin::assets::AssetRegistry& asset_registry() const;
    const sentwin::assets::AssetRegistry& artifact_registry() const;
    const sentwin::assets::PersistentArtifactRegistry&
        persistent_artifact_registry() const;
    const std::vector<sentwin::assets::AssetRegistryChange>&
        last_asset_registry_changes() const;
    const std::vector<sentwin::assets::AssetRegistryChange>&
        last_artifact_registry_changes() const;
    std::shared_ptr<sentwin::assets::ModelAsset> load_cpu_model_asset(
        const std::filesystem::path& artifact_path,
        sentwin::assets::ArtifactLoadStatistics* statistics = nullptr,
        bool* cache_hit = nullptr,
        std::string* error = nullptr);
    std::shared_ptr<sentwin::assets::MeshAsset> load_cpu_mesh_asset(
        const std::filesystem::path& artifact_path,
        sentwin::assets::ArtifactLoadStatistics* statistics = nullptr,
        bool* cache_hit = nullptr,
        std::string* error = nullptr);
    void invalidate_cpu_asset(const std::string& asset_uuid);
    void apply_model_delete_result(
        const std::filesystem::path& source_path,
        const sentwin::assets::ModelAssetDeletionResult& result);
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
        const sentwin::assets::ModelSourceMeta& source_meta,
        std::string* error = nullptr);
    bool prepare_environment_commit(); // cancel/poll background saves; never waits
    bool apply_environment_import_completed(const sentwin::assets::PersistentArtifactRegistry&,
        const sentwin::assets::EnvironmentAsset&,std::string* error=nullptr);
    bool apply_script_compilation_completed(
        const std::string& project_uuid,
        std::uint64_t compile_generation,
        const std::filesystem::path& assembly_path,
        std::string* error = nullptr);
    sentwin::assets::CpuAssetCacheStatistics cpu_asset_cache_statistics() const;
    bool cpu_artifact_key(
        const std::filesystem::path& artifact_path,
        sentwin::assets::AssetType expected_type,
        sentwin::assets::CpuAssetCacheKey& key,
        std::string* error = nullptr);
    uint64_t artifact_registry_generation() const;
    std::optional<std::filesystem::path> reference_source_path(
        const std::string& asset_uuid) const;
    std::optional<std::string> model_artifact_uuid_for_source(
        const std::filesystem::path& source_path) const;
    sentwin::assets::CpuAssetCache& cpu_asset_cache();
    const sentwin::core::ProjectContext& project_context() const {
        return project_context_;
    }

private:
    std::string primitive_mesh_name(PrimitiveMeshType type) const;
    std::string primitive_mesh_id(PrimitiveMeshType type) const;
    void refresh_asset_registry(const std::filesystem::path& asset_root);
    void load_registered_material_assets(const std::filesystem::path& asset_root);
    void material_load_failed(const std::string& uuid,const std::string& diagnostic);
    void clear_material_load_error(const std::string& uuid);
    void advance_material_generation(const std::string& uuid);
    void registry_mutated();

private:
    std::map<PrimitiveMeshType, std::shared_ptr<MeshAsset>> primitive_meshes_;
    std::map<std::string, std::shared_ptr<MaterialAsset>> material_assets_;
    std::map<std::string,sentwin::assets::MaterialResourceStatus> material_load_errors_;
    std::shared_ptr<MaterialAsset> missing_material_;
    std::set<std::string> material_missing_reports_;
    std::set<std::string> pending_material_updates_;
    std::map<std::string,uint64_t> material_content_generations_;
    uint64_t material_status_generation_ = 0;
    sentwin::assets::AssetRegistry asset_registry_;
    sentwin::assets::AssetRegistry artifact_registry_;
    sentwin::assets::PersistentArtifactRegistry persistent_artifact_registry_;
    std::vector<sentwin::assets::AssetRegistryChange> last_asset_registry_changes_;
    std::vector<sentwin::assets::AssetRegistryChange>
        last_artifact_registry_changes_;
    sentwin::assets::CpuAssetCache cpu_asset_cache_;
    std::atomic_uint64_t artifact_registry_generation_{0};
    sentwin::core::ProjectContext project_context_;
    bool runtime_registry_read_only_ = false;
    sentwin::assets::diagnostics::Report registry_diagnostics_;
    bool registry_initialized_=false, registry_interactive_=false, registry_check_requested_=false, registry_full_requested_=false;
    uint64_t registry_operation_token_=1;
    std::shared_ptr<sentwin::assets::RegistryVerificationJob> registry_job_;
    std::shared_ptr<sentwin::assets::RegistryVerificationResult> registry_result_;
    std::shared_ptr<sentwin::assets::RegistryVerificationRequest> registry_build_;
    std::string registry_copy_after_;
    bool registry_copy_artifacts_=false;
    std::shared_ptr<std::atomic_bool> registry_save_cancel_;
    struct RegistrySaveResult {bool success=false;std::string error;double milliseconds=0;};
    std::future<RegistrySaveResult> registry_save_;
    RegistryMaintenanceStatus registry_status_;
    std::function<void(std::string)> registry_progress_;
    std::chrono::steady_clock::time_point registry_started_{}, registry_next_check_{};
    std::filesystem::file_time_type registry_disk_time_{};
    uint64_t registry_disk_size_=0;
    std::string registry_audit_after_;
    size_t registry_source_cursor_=0,registry_artifact_cursor_=0,registry_metadata_cursor_=0;
    bool registry_published_=false;
    bool registry_save_failed_=false;
    uint64_t registry_last_pumped_generation_=0;
};
