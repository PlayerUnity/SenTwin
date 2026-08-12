#include "ModelImportTransaction.h"

#include "../AssetUuid.h"
#include "../artifact/ModelArtifact.h"
#include "../artifact/ModelContainerArtifact.h"
#include "../artifact/PersistentArtifactRegistry.h"

#include <chrono>
#include <system_error>
#include <vector>

namespace {

using namespace nexus::assets;
using Clock = std::chrono::steady_clock;

double milliseconds(Clock::time_point begin, Clock::time_point end) {
    return std::chrono::duration<double, std::milli>(end - begin).count();
}

void fail(std::string* error, const std::string& message) {
    if (error) *error = message;
}

struct StagedArtifact {
    std::filesystem::path staged_path;
    std::filesystem::path final_path;
    std::filesystem::path backup_path;
    bool previously_existed = false;
    bool backup_prepared = false;
};

template<typename T>
bool stage_asset(
    const std::shared_ptr<T>& asset,
    const std::filesystem::path& staging_root,
    const std::filesystem::path& artifact_root,
    const std::filesystem::path& relative_path,
    AssetType type,
    std::vector<StagedArtifact>& staged,
    ModelImportCommitResult& result,
    std::string* error) {
    if (!asset) return true;
    StagedArtifact item;
    item.staged_path = staging_root / "new" / relative_path;
    item.final_path = artifact_root / relative_path;
    item.backup_path = staging_root / "backup" / relative_path;
    const auto write_begin = Clock::now();
    if (!ModelArtifactWriter::write(*asset, item.staged_path, error))
        return false;
    result.write_milliseconds += milliseconds(write_begin, Clock::now());
    std::error_code size_error;
    result.artifact_bytes +=
        std::filesystem::file_size(item.staged_path, size_error);
    const auto verify_begin = Clock::now();
    if (!ModelArtifactVerifier::verify(
            item.staged_path, type, error)) return false;
    result.verify_milliseconds += milliseconds(verify_begin, Clock::now());
    staged.push_back(std::move(item));
    return true;
}

bool stage_model_container(
    const ModelImportResult& import_result,
    const std::filesystem::path& staging_root,
    const std::filesystem::path& artifact_root,
    std::vector<StagedArtifact>& staged,
    ModelImportCommitResult& result,
    std::string* error) {
    ModelContainerPackage package;
    if (!import_result.model || !pack_model_container(
            *import_result.model, import_result.meshes, package, error))
        return false;
    StagedArtifact item;
    const auto relative_path = std::filesystem::path("models") /
        (import_result.model->handle.uuid + ".nmodel");
    item.staged_path = staging_root / "new" / relative_path;
    item.final_path = artifact_root / relative_path;
    item.backup_path = staging_root / "backup" / relative_path;
    const auto write_begin = Clock::now();
    if (!ModelContainerIndexWriter::write(package, item.staged_path, error))
        return false;
    result.write_milliseconds += milliseconds(write_begin, Clock::now());
    std::error_code size_error;
    result.artifact_bytes += std::filesystem::file_size(
        item.staged_path, size_error);
    const auto verify_begin = Clock::now();
    ModelContainerPackage verified;
    std::vector<std::shared_ptr<MeshAsset>> verified_meshes;
    if (!ModelContainerIndexReader::read(
            item.staged_path, verified, error) ||
        !unpack_model_container_meshes(verified, verified_meshes, error))
        return false;
    result.verify_milliseconds += milliseconds(verify_begin, Clock::now());
    staged.push_back(std::move(item));
    return true;
}

bool backup_file(
    const std::filesystem::path& source,
    const std::filesystem::path& backup,
    bool& existed,
    std::string* error) {
    std::error_code filesystem_error;
    existed = std::filesystem::exists(source, filesystem_error);
    if (filesystem_error) {
        fail(error, filesystem_error.message());
        return false;
    }
    if (!existed) return true;
    std::filesystem::create_directories(backup.parent_path(), filesystem_error);
    if (!filesystem_error)
        std::filesystem::copy_file(source, backup,
            std::filesystem::copy_options::overwrite_existing,
            filesystem_error);
    if (filesystem_error) {
        fail(error, "Cannot back up '" + source.string() + "': " +
            filesystem_error.message());
        return false;
    }
    return true;
}

void restore_file(
    const std::filesystem::path& final_path,
    const std::filesystem::path& backup_path,
    bool existed) {
    std::error_code error;
    std::filesystem::remove(final_path, error);
    if (!existed) return;
    error.clear();
    std::filesystem::create_directories(final_path.parent_path(), error);
    error.clear();
    std::filesystem::copy_file(backup_path, final_path,
        std::filesystem::copy_options::overwrite_existing, error);
}

} // namespace

namespace nexus::assets {

bool ModelImportTransaction::commit(
    const std::filesystem::path& project_source_path,
    const MeshImportSettings& settings,
    ModelImportResult& import_result,
    ModelImportCommitResult& result,
    std::string* error,
    const std::filesystem::path& artifact_root,
    const std::filesystem::path& registry_path,
    const ModelImportCommitOptions& options) const {
    result = {};
    if (project_source_path.empty() || !project_source_path.is_absolute() ||
        artifact_root.empty() || !artifact_root.is_absolute() ||
        registry_path.empty() || !registry_path.is_absolute()) {
        fail(error, "Model import transaction paths must be absolute");
        return false;
    }
    const auto total_begin = Clock::now();
    if (!prepare_model_source_meta(
            project_source_path, settings, import_result,
            result.source_meta, error)) {
        return false;
    }
    const bool write_container = options.write_model && options.write_meshes;
    if (write_container) {
        result.source_meta.model_artifact_version =
            kModelContainerArtifactFormatVersion;
        result.source_meta.mesh_artifact_version =
            kModelContainerArtifactFormatVersion;
    } else if (!options.write_model && !options.write_meshes) {
        ArtifactIdentity existing_model;
        const auto existing_path = artifact_root / "models" /
            (import_result.model->handle.uuid + ".nmodel");
        if (read_artifact_identity(
                existing_path, existing_model, nullptr) &&
            existing_model.header.format_version ==
                kModelContainerArtifactFormatVersion) {
            result.source_meta.model_artifact_version =
                kModelContainerArtifactFormatVersion;
            result.source_meta.mesh_artifact_version =
                kModelContainerArtifactFormatVersion;
        }
    }

    const std::filesystem::path transaction_root =
        artifact_root.parent_path() / "ImportTransactions" /
        generate_asset_uuid();
    std::vector<StagedArtifact> staged;
    const auto relative = [](const char* directory,
                             const AssetHandle& handle,
                             const char* extension) {
        return std::filesystem::path(directory) /
            (handle.uuid + extension);
    };
    if (write_container &&
        !stage_model_container(import_result, transaction_root, artifact_root,
            staged, result, error)) {
        std::error_code cleanup_error;
        std::filesystem::remove_all(transaction_root, cleanup_error);
        return false;
    }
    if (options.write_model && !write_container &&
        !stage_asset(import_result.model, transaction_root, artifact_root,
            relative("models", import_result.model->handle, ".nmodel"),
            AssetType::Model, staged, result, error)) {
        std::error_code cleanup_error;
        std::filesystem::remove_all(transaction_root, cleanup_error);
        return false;
    }
    if (options.write_meshes && !write_container)
      for (const auto& asset : import_result.meshes)
        if (!stage_asset(asset, transaction_root, artifact_root,
                relative("meshes", asset->handle, ".nmesh"),
                AssetType::Mesh, staged, result, error))
            goto stage_failed;
    if (options.write_materials)
      for (const auto& asset : import_result.materials)
        if (!stage_asset(asset, transaction_root, artifact_root,
                relative("materials", asset->handle, ".nmaterial"),
                AssetType::Material, staged, result, error))
            goto stage_failed;
    if (options.write_textures)
      for (const auto& asset : import_result.textures)
        if (!stage_asset(asset, transaction_root, artifact_root,
                relative("textures", asset->handle, ".ntexture"),
                AssetType::Texture, staged, result, error))
            goto stage_failed;

    {
        const std::filesystem::path meta_path =
            model_meta_path(project_source_path);
        const std::filesystem::path meta_backup =
            transaction_root / "control" / "source.meta";
        const std::filesystem::path registry_backup =
            transaction_root / "control" / "ArtifactRegistry.nregistry";
        bool meta_existed = false;
        bool registry_existed = false;
        if (!backup_file(meta_path, meta_backup, meta_existed, error) ||
            !backup_file(registry_path, registry_backup,
                registry_existed, error)) {
            goto stage_failed;
        }
        const auto publish_begin = Clock::now();
        for (StagedArtifact& item : staged) {
            if (!backup_file(item.final_path, item.backup_path,
                    item.previously_existed, error)) {
                for (const StagedArtifact& rollback : staged)
                    if (rollback.backup_prepared)
                        restore_file(rollback.final_path, rollback.backup_path,
                            rollback.previously_existed);
                goto stage_failed;
            }
            item.backup_prepared = true;
            std::error_code filesystem_error;
            std::filesystem::create_directories(
                item.final_path.parent_path(), filesystem_error);
            if (!filesystem_error)
                std::filesystem::remove(item.final_path, filesystem_error);
            if (!filesystem_error)
                std::filesystem::rename(
                    item.staged_path, item.final_path, filesystem_error);
            if (filesystem_error) {
                fail(error, "Cannot publish Artifact '" +
                    item.final_path.string() + "': " +
                    filesystem_error.message());
                for (const StagedArtifact& rollback : staged)
                    if (rollback.backup_prepared)
                        restore_file(rollback.final_path, rollback.backup_path,
                            rollback.previously_existed);
                goto stage_failed;
            }
        }
        result.publish_milliseconds +=
            milliseconds(publish_begin, Clock::now());

        const auto registry_begin = Clock::now();
        PersistentArtifactRegistry registry;
        std::string commit_error;
        if (!registry.load(registry_path, &commit_error)) {
            fail(error, commit_error);
        } else {
            const std::vector<PersistentArtifactEntry> previous_entries =
                registry.entries_for_source(result.source_meta.source_uuid);
            const size_t published_artifact_count = staged.size();
            registry.update_model_import(result.source_meta, import_result);
            std::set<std::string> current_uuids;
            bool stale_cleanup_succeeded = true;
            for (const PersistentArtifactEntry& entry :
                 registry.entries_for_source(result.source_meta.source_uuid))
                current_uuids.insert(entry.uuid);
            for (const PersistentArtifactEntry& previous : previous_entries) {
                if (current_uuids.contains(previous.uuid)) continue;
                bool externally_referenced = false;
                for (const std::string& dependent_uuid :
                     registry.dependents(previous.uuid)) {
                    const PersistentArtifactEntry* dependent =
                        registry.find(dependent_uuid);
                    externally_referenced |= dependent &&
                        dependent->source_uuid !=
                            result.source_meta.source_uuid;
                }
                if (externally_referenced) {
                    registry.upsert(previous);
                    continue;
                }
                StagedArtifact stale;
                stale.final_path =
                    artifact_root / previous.relative_path;
                stale.backup_path =
                    transaction_root / "stale" /
                    previous.relative_path;
                if (!backup_file(
                        stale.final_path, stale.backup_path,
                        stale.previously_existed, &commit_error)) {
                    fail(error, commit_error);
                    stale_cleanup_succeeded = false;
                    break;
                }
                stale.backup_prepared = true;
                std::error_code remove_error;
                std::filesystem::remove(stale.final_path, remove_error);
                if (remove_error) {
                    fail(error, "Cannot remove obsolete Artifact: " +
                        remove_error.message());
                    stale_cleanup_succeeded = false;
                    break;
                }
                staged.push_back(std::move(stale));
            }
            if (!stale_cleanup_succeeded) {
                // Continue to the common rollback path below.
            } else
            if (!save_model_source_meta(
                    result.source_meta, meta_path, &commit_error) ||
                !registry.save(registry_path, &commit_error)) {
                fail(error, commit_error);
            } else {
                result.artifact_count = published_artifact_count;
                result.registry_milliseconds =
                    milliseconds(registry_begin, Clock::now());
                result.total_milliseconds =
                    milliseconds(total_begin, Clock::now());
                std::error_code cleanup_error;
                std::filesystem::remove_all(
                    transaction_root, cleanup_error);
                return true;
            }
        }
        for (const StagedArtifact& rollback : staged)
            if (rollback.backup_prepared)
                restore_file(rollback.final_path, rollback.backup_path,
                    rollback.previously_existed);
        restore_file(meta_path, meta_backup, meta_existed);
        restore_file(registry_path, registry_backup, registry_existed);
    }

stage_failed:
    {
        std::error_code cleanup_error;
        std::filesystem::remove_all(transaction_root, cleanup_error);
    }
    return false;
}

} // namespace nexus::assets
