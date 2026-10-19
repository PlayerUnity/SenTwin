#pragma once

#include "../registry/AssetRegistryEntry.h"
#include "../import/ImportTypes.h"
#include "../import/ModelSourceMeta.h"
#include "../import/ModelAssetDeletionService.h"

#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace nexus::assets {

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
};

class PersistentArtifactRegistry {
public:
    static constexpr uint32_t kVersion = 1;

    bool load(const std::filesystem::path& path, std::string* error = nullptr);
    bool save(const std::filesystem::path& path, std::string* error = nullptr) const;
    void update_model_import(
        const ModelSourceMeta& meta,
        const ModelImportResult& result);
    const PersistentArtifactEntry* find(std::string_view uuid) const;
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
    std::optional<ArtifactLifecycleState> source_state(
        std::string_view source_uuid) const;
    void remove(const std::set<std::string>& uuids);
    void upsert(PersistentArtifactEntry entry);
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
};

} // namespace nexus::assets
