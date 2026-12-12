#pragma once

#include "../registry/AssetRegistryEntry.h"
#include "../registry/AssetRegistry.h"
#include "../../core/ProjectContext.h"
#include "../RegistryDiagnostics.h"
#include "../import/ImportTypes.h"
#include "../import/ModelSourceMeta.h"
#include "../import/ModelAssetDeletionService.h"

#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include <atomic>
#include <memory>
#include <functional>

namespace sentwin::assets {
struct EnvironmentAsset;

enum class ArtifactLifecycleState : uint8_t {
    Valid,
    SourceMissing,
    ArtifactMissing,
    Orphaned,
    ImportFailed,
    Deleting,
    Deleted,
};

struct PersistentArtifactEntry {
    std::string uuid;
    AssetType type = AssetType::Unknown;
    std::filesystem::path relative_path;
    std::string source_uuid;
    std::filesystem::path source_path;
    std::vector<std::string> dependencies;
    uint32_t format_version = 1;
    ArtifactLifecycleState state = ArtifactLifecycleState::Valid;
    ModelPrefabSummary model_prefab;
    std::string model_generation;
};

struct ModelContainerIndex;

// The atomic sidecar replacement selects the candidate Registry rows. Until
// that point a reader of the journal still gets the previous rows.
struct ModelImportPublication {
    std::string source_uuid;
    std::string generation;
    std::filesystem::path meta_path;
    std::filesystem::path staged_meta;
    std::vector<PersistentArtifactEntry> previous;
    std::optional<ArtifactLifecycleState> previous_state;
    std::function<bool()> can_publish_meta;
};

// Discovery/identity cache in the existing Registry, not proof of file validity.
struct RegistryFileFingerprint {
    uint64_t bytes = 0, meta_bytes = 0;
    int64_t modified = 0, meta_modified = 0;
    std::string uuid, source_uuid, content_hash;
    std::vector<std::string> owned_artifacts;
    std::map<std::string, std::filesystem::path> model_artifact_paths;
    ModelPrefabSummary model_prefab;
    std::string model_generation;
    uint32_t format_version = 0;
    bool valid = true;
    auto operator<=>(const RegistryFileFingerprint&) const = default;
};
struct RegistryVerificationControl {
    std::atomic_bool cancelled{false};
    std::atomic_uint64_t visited{0}, parsed{0};
    std::string audit_after;
    uint32_t audit_limit = 0;
    std::function<void(uint64_t)> on_progress; // synchronous recovery only
};
struct RegistryVerificationReport {
    diagnostics::Report phases;
    uint64_t checked = 0, source_parsed = 0, meta_parsed = 0, identity_parsed = 0, dependencies_rebuilt = 0;
    bool changed = false, cancelled = false;
    std::vector<std::string> issues;
    std::vector<std::filesystem::path> needs_metadata;
    std::vector<std::string> source_content_changes, artifact_content_changes;
    std::string audit_after;
};

class PersistentArtifactRegistry {
public:
    static constexpr uint32_t kVersion = 2;

    bool load(const std::filesystem::path& path, std::string* error = nullptr);
    bool save(const std::filesystem::path& path, std::string* error = nullptr,
        const std::function<bool()>& can_publish = {},
        const ModelImportPublication* model_import = nullptr) const;
    bool startup_index_valid(const core::ProjectContext& context) const;
    const AssetRegistry& indexed_sources() const { return indexed_sources_; }
    const AssetRegistry& indexed_artifacts() const { return indexed_artifacts_; }
    // Called on a private worker-owned copy. Full repair is explicit; ordinary
    // verification reuses per-file identity/ownership/dependency records.
    bool verify_index(const core::ProjectContext& context, bool full_repair, bool allow_metadata_creation,
        const std::shared_ptr<RegistryVerificationControl>& control, RegistryVerificationReport& report,
        const AssetRegistry* known_sources = nullptr);
    bool resolve_missing_source_metadata(const core::ProjectContext&, const std::filesystem::path&, std::string* error);
    void update_model_import(
        const ModelSourceMeta& meta,
        const ModelImportResult& result);
    const PersistentArtifactEntry* find(std::string_view uuid) const;
    const PersistentArtifactEntry* find_model_prefab(std::string_view uuid) const;
    bool read_model_prefab(std::string_view uuid, const std::filesystem::path& artifact_root,
        ModelContainerIndex&, std::string* error = nullptr) const;
    std::vector<PersistentArtifactEntry> entries_for_source(
        std::string_view source_uuid) const;
    std::vector<std::string> dependencies(std::string_view uuid) const;
    std::vector<std::string> dependents(std::string_view uuid) const;
    std::vector<std::string> transitive_dependencies(
        std::string_view uuid) const;
    bool is_shared(std::string_view uuid) const;
    bool mark_source_deleting(std::string_view source_uuid);
    size_t remove_artifacts(const std::set<std::string>& uuids);
    size_t remove_artifacts(const std::vector<std::string>& uuids);
    bool mark_source_deleted(std::string_view source_uuid);
    bool mark_source_missing(std::string_view source_uuid);
    bool apply_delete_result(const ModelAssetDeletionResult& result);
    std::set<std::string> removable_artifacts_for_sources(
        const std::set<std::string>& source_uuids) const;
    std::optional<ArtifactLifecycleState> source_state(
        std::string_view source_uuid) const;
    void remove(const std::set<std::string>& uuids);
    void upsert(PersistentArtifactEntry entry);
    // Narrow import publication: update the SAME startup identity index for
    // one source + five cooked files, without scanning unrelated assets.
    bool index_imported_environment(const core::ProjectContext&, const EnvironmentAsset&, std::string* error);
    bool reconcile(
        const std::filesystem::path& artifact_root,
        std::string* error = nullptr);
    bool repair_from_disk(
        const std::filesystem::path& asset_root,
        const std::filesystem::path& artifact_root,
        std::string* error = nullptr,
        std::optional<std::filesystem::file_time_type> dependency_cache_cutoff = std::nullopt);
    size_t last_dependency_rebuild_count() const { return last_dependency_rebuild_count_; }
    size_t clean_unused(
        const std::filesystem::path& artifact_root,
        std::vector<std::filesystem::path>* removed_paths = nullptr);
    void update_source_path(
        std::string_view source_uuid,
        const std::filesystem::path& source_path);
    void set_source_state(
        std::string_view source_uuid,
        ArtifactLifecycleState state);
    const std::map<std::string, PersistentArtifactEntry>& entries() const {
        return entries_;
    }

private:
    void rebuild_reverse_dependencies();
    size_t last_dependency_rebuild_count_ = 0;
    std::map<std::string, PersistentArtifactEntry> entries_;
    std::map<std::string, std::set<std::string>> dependents_by_uuid_;
    std::map<std::string, ArtifactLifecycleState> source_states_;
    std::string indexed_project_uuid_, indexed_clock_;
    std::filesystem::path indexed_asset_root_, indexed_artifact_root_;
    bool index_complete_ = false;
    AssetRegistry indexed_sources_, indexed_artifacts_;
    std::map<std::string, RegistryFileFingerprint> indexed_files_;
};

} // namespace sentwin::assets
