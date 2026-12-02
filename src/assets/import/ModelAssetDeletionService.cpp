#include "ModelAssetDeletionService.h"

#include "../AssetUuid.h"
#include "../artifact/PersistentArtifactRegistry.h"
#include "ModelSourceMeta.h"
#include "ModelTextureDependency.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <set>

namespace {

using namespace sentwin::assets;

void fail(std::string* error, const std::string& message) {
    if (error) *error = message;
}

bool safe_relative_path(const std::filesystem::path& path) {
    if (path.empty() || path.is_absolute() || path.has_root_path()) return false;
    for (const auto& component : path.lexically_normal())
        if (component == "..") return false;
    return true;
}

struct MovedFile {
    std::filesystem::path original;
    std::filesystem::path backup;
};

bool move_to_backup(
    const std::filesystem::path& source,
    const std::filesystem::path& backup,
    std::vector<MovedFile>& moved,
    std::string* error) {
    std::error_code filesystem_error;
    if (!std::filesystem::exists(source, filesystem_error)) {
        fail(error, "Deletion target does not exist: " + source.string());
        return false;
    }
    std::filesystem::create_directories(
        backup.parent_path(), filesystem_error);
    if (!filesystem_error)
        std::filesystem::rename(source, backup, filesystem_error);
    if (filesystem_error) {
        fail(error, "Cannot move deletion target '" + source.string() +
            "' to transaction backup: " + filesystem_error.message());
        return false;
    }
    moved.push_back({source, backup});
    return true;
}

void rollback_moves(const std::vector<MovedFile>& moved) {
    for (auto iterator = moved.rbegin(); iterator != moved.rend(); ++iterator) {
        std::error_code error;
        std::filesystem::create_directories(
            iterator->original.parent_path(), error);
        error.clear();
        std::filesystem::rename(
            iterator->backup, iterator->original, error);
    }
}

} // namespace

namespace sentwin::assets {

bool ModelAssetDeletionService::analyze(
    const std::filesystem::path& project_source_path,
    ModelAssetDeletionPreview& preview,
    std::string* error,
    const std::filesystem::path& registry_path) const {
    preview = {};
    if (project_source_path.empty() || !project_source_path.is_absolute() ||
        registry_path.empty() || !registry_path.is_absolute()) {
        fail(error, "Model deletion analysis paths must be absolute");
        return false;
    }
    ModelSourceMeta meta;
    if (!load_model_source_meta(
            model_meta_path(project_source_path), meta, error))
        return false;
    preview.source_uuid = meta.source_uuid;
    preview.model_artifact_uuid = meta.model_artifact_uuid;
    PersistentArtifactRegistry registry;
    if (!registry.load(registry_path, error)) return false;
    const auto owned = registry.entries_for_source(meta.source_uuid);
    if (owned.empty()) {
        fail(error, "No Artifact ownership records exist for this Model");
        return false;
    }
    std::set<std::string> owned_ids;
    for (const auto& entry : owned) {
        owned_ids.insert(entry.uuid);
        preview.owned_artifact_uuids.push_back(entry.uuid);
        if (entry.type == AssetType::Mesh)
            preview.mesh_artifact_uuids.push_back(entry.uuid);
        if (entry.type == AssetType::Texture)
            preview.texture_artifact_uuids.push_back(entry.uuid);
    }
    for (const auto& entry : owned) {
        bool shared = false;
        for (const std::string& dependent : registry.dependents(entry.uuid))
            shared |= !owned_ids.contains(dependent);
        if (shared) {
            ++preview.shared_preserved;
            continue;
        }
        switch (entry.type) {
        case AssetType::Model: ++preview.models; break;
        case AssetType::Mesh: ++preview.meshes; break;
        case AssetType::Material: ++preview.materials; break;
        case AssetType::Texture: ++preview.textures; break;
        default: break;
        }
    }
    return true;
}

bool ModelAssetDeletionService::remove(
    const std::filesystem::path& project_source_path,
    ModelAssetDeletionResult& result,
    std::string* error,
    const std::filesystem::path& artifact_root,
    const std::filesystem::path& registry_path) const {
    result = {};
    if (project_source_path.empty() || !project_source_path.is_absolute() ||
        artifact_root.empty() || !artifact_root.is_absolute() ||
        registry_path.empty() || !registry_path.is_absolute()) {
        fail(error, "Model deletion paths must be absolute");
        return false;
    }
    const std::filesystem::path meta_path =
        model_meta_path(project_source_path);
    ModelSourceMeta meta;
    if (!load_model_source_meta(meta_path, meta, error)) return false;
    result.source_uuid = meta.source_uuid;
    result.model_artifact_uuid = meta.model_artifact_uuid;

    PersistentArtifactRegistry registry;
    if (!registry.load(registry_path, error)) return false;
    const std::vector<PersistentArtifactEntry> owned =
        registry.entries_for_source(meta.source_uuid);
    if (owned.empty()) {
        fail(error, "Persistent Artifact Registry has no entries for Source UUID '" +
            meta.source_uuid + "'");
        return false;
    }

    std::set<std::string> deletable;
    for (const PersistentArtifactEntry& entry : owned)
        deletable.insert(entry.uuid);
    bool changed = true;
    while (changed) {
        changed = false;
        std::vector<std::string> preserve;
        for (const std::string& uuid : deletable) {
            for (const std::string& dependent : registry.dependents(uuid)) {
                if (!deletable.contains(dependent)) {
                    preserve.push_back(uuid);
                    break;
                }
            }
        }
        for (const std::string& uuid : preserve)
            changed |= deletable.erase(uuid) > 0;
    }

    for (const PersistentArtifactEntry& entry : owned) {
        if (!deletable.contains(entry.uuid))
            result.preserved_shared_artifact_uuids.push_back(entry.uuid);
    }
    if (!deletable.contains(meta.model_artifact_uuid)) {
        fail(error, "Model Artifact has an external dependent and cannot be deleted");
        return false;
    }

    const std::filesystem::path transaction_root =
        artifact_root.parent_path() / "DeleteTransactions" /
        generate_asset_uuid();
    const std::filesystem::path registry_backup =
        transaction_root / "control/ArtifactRegistry.registry";
    std::error_code filesystem_error;
    std::filesystem::create_directories(
        registry_backup.parent_path(), filesystem_error);
    if (!filesystem_error)
        std::filesystem::copy_file(
            registry_path, registry_backup,
            std::filesystem::copy_options::overwrite_existing,
            filesystem_error);
    if (filesystem_error) {
        fail(error, "Cannot back up persistent Artifact Registry: " +
            filesystem_error.message());
        return false;
    }

    const auto file_delete_begin = std::chrono::steady_clock::now();
    std::vector<MovedFile> moved;
    const std::filesystem::path dependency_root =
        project_model_texture_dependency_root(
            project_source_path);
    if (!move_to_backup(
            project_source_path, transaction_root / "source" /
                project_source_path.filename(),
            moved, error) ||
        !move_to_backup(
            meta_path, transaction_root / "source" /
                meta_path.filename(),
            moved, error)) {
        rollback_moves(moved);
        std::filesystem::remove_all(transaction_root, filesystem_error);
        return false;
    }
    if (std::filesystem::exists(
            dependency_root, filesystem_error) &&
        !move_to_backup(
            dependency_root,
            transaction_root / "source" /
                dependency_root.filename(),
            moved, error)) {
        rollback_moves(moved);
        std::filesystem::remove_all(
            transaction_root, filesystem_error);
        return false;
    }

    for (const std::string& uuid : deletable) {
        const PersistentArtifactEntry* entry = registry.find(uuid);
        if (!entry || !safe_relative_path(entry->relative_path) ||
            !move_to_backup(
                artifact_root / entry->relative_path,
                transaction_root / "artifacts" / entry->relative_path,
                moved, error)) {
            rollback_moves(moved);
            std::filesystem::remove_all(transaction_root, filesystem_error);
            return false;
        }
    }
    result.file_delete_milliseconds =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - file_delete_begin).count();

    result.deleted_artifact_uuids.assign(
        deletable.begin(), deletable.end());
    const auto registry_commit_begin = std::chrono::steady_clock::now();
    if (!registry.apply_delete_result(result)) {
        rollback_moves(moved);
        std::filesystem::copy_file(
            registry_backup, registry_path,
            std::filesystem::copy_options::overwrite_existing,
            filesystem_error);
        std::filesystem::remove_all(transaction_root, filesystem_error);
        fail(error, "Cannot apply persistent Artifact deletion mutation");
        return false;
    }
    std::string save_error;
    if (!registry.save(registry_path, &save_error)) {
        rollback_moves(moved);
        std::filesystem::copy_file(
            registry_backup, registry_path,
            std::filesystem::copy_options::overwrite_existing,
            filesystem_error);
        std::filesystem::remove_all(transaction_root, filesystem_error);
        fail(error, "Cannot commit Artifact Registry deletion: " + save_error);
        return false;
    }
    result.registry_commit_milliseconds =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - registry_commit_begin).count();

    std::filesystem::remove_all(transaction_root, filesystem_error);
    if (filesystem_error) {
        // The source, Artifacts, and Registry are already committed. Leaving
        // a recovery backup is preferable to reporting the deletion itself
        // as failed.
        if (error) {
            *error = "Deletion committed, but transaction backup cleanup "
                "failed: " + filesystem_error.message();
        }
    }
    return true;
}

} // namespace sentwin::assets
