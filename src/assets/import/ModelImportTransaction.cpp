#include "ModelImportTransaction.h"
#include "../model/SkeletonAsset.h"
#include "../model/AnimationAsset.h"
#include "../model/PublishedSkinBinding.h"

#include "../AssetUuid.h"
#include "../artifact/ModelArtifact.h"
#include "../artifact/ModelContainerArtifact.h"
#include "../artifact/PersistentArtifactRegistry.h"
#include "../model/ModelPrefabData.h"
#include "ModelFileFingerprint.h"
#include "ModelImportService.h"
#include "../../core/Utf8Path.h"

#include <chrono>
#include <algorithm>
#include <mutex>
#include <set>
#include <system_error>

namespace {

using namespace sentwin::assets;
using Clock = std::chrono::steady_clock;

double milliseconds(Clock::time_point begin, Clock::time_point end) {
    return std::chrono::duration<double, std::milli>(end - begin).count();
}

bool fail(std::string* error, std::string message) {
    if (error) *error = std::move(message);
    return false;
}

struct CandidateFiles {
    std::filesystem::path staging;
    std::filesystem::path generation;
    std::filesystem::path meta;
    bool committed = false;
    bool generation_installed = false;

    ~CandidateFiles() {
        std::error_code ignored;
        std::filesystem::remove_all(staging, ignored);
        std::filesystem::remove(meta, ignored);
        if (!committed && generation_installed)
            std::filesystem::remove_all(generation, ignored);
    }
};

template<typename T>
bool stage_asset(const T& asset, const std::filesystem::path& path, AssetType type,
    ModelImportCommitResult& result, std::string* error) {
    const auto write_begin = Clock::now();
    if (!ModelArtifactWriter::write(asset, path, error)) return false;
    const auto verify_begin = Clock::now();
    result.write_milliseconds += milliseconds(write_begin, verify_begin);
    if (!ModelArtifactVerifier::verify(path, type, error)) return false;
    result.verify_milliseconds += milliseconds(verify_begin, Clock::now());
    result.artifact_bytes += std::filesystem::file_size(path);
    ++result.artifact_count;
    return true;
}

ModelPrefabTemplate template_projection(const ModelSourceMeta& meta, const ModelImportResult& import) {
    ModelPrefabTemplate prefab;
    prefab.diagnostic = meta.model_prefab_diagnostic;
    if (!prefab.diagnostic.empty() || meta.model_prefab_uuid.empty()) return prefab;
    prefab.uuid = meta.model_prefab_uuid;
    for (const auto& node : meta.prefab_identities.at("nodes")) prefab.node_ids.push_back(node.id);
    const auto& slots = meta.prefab_identities.at("slots");
    size_t cursor = 0;
    for (const auto& mesh : import.meshes) {
        auto& mesh_slots = prefab.mesh_slots.emplace_back();
        for (size_t j = 0; j < mesh->submeshes.size(); ++j)
            mesh_slots.push_back(slots.at(cursor++).id);
    }
    return prefab;
}

bool verify_legacy_position_table(const ModelSourceMeta& old,
    const std::filesystem::path& artifact_root, std::string* error, bool require_published = false) {
    if (old.model_artifact_uuid.empty() || !old.prefab_identities.empty()) return true;
    const auto path = artifact_root /
        model_owned_artifact_path(old, old.model_artifact_uuid, "models", ".model");
    if (!std::filesystem::is_regular_file(path))
        return !require_published || fail(error, "The original Model is unavailable for rig migration");
    std::vector<std::string> meshes, materials;
    if (old.model_artifact_version == kModelContainerArtifactFormatVersion) {
        ModelContainerIndex index;
        if (!ModelContainerIndexReader::read_metadata_only(path, index, kMaxModelContainerMetadataBytes, error))
            return false;
        if (index.model_ref.uuid != old.model_artifact_uuid)
            return fail(error, "Legacy Model Artifact UUID differs from its sidecar");
        for (const auto& mesh : index.meshes) meshes.push_back(mesh.mesh_ref.uuid);
        for (const auto& material : index.material_refs) materials.push_back(material.uuid);
    } else {
        ModelAsset model;
        if (!ModelArtifactReader::read(path, model, error)) return false;
        if (model.handle.uuid != old.model_artifact_uuid)
            return fail(error, "Legacy Model Artifact UUID differs from its sidecar");
        for (const auto& mesh : model.mesh_refs) meshes.push_back(mesh.uuid);
        for (const auto& material : model.material_refs) materials.push_back(material.uuid);
    }
    if (meshes != old.mesh_artifact_uuids || materials != old.material_artifact_uuids)
        return fail(error, "Legacy Mesh or Material positions do not match the published Model Artifact");
    return true;
}

bool has_legacy_model_without_sidecar(const ModelImportResult& imported,
    const std::filesystem::path& artifact_root, const PersistentArtifactRegistry& registry) {
    const auto& model = *imported.model;
    const auto& uuid = model.handle.uuid;
    if (registry.find(uuid) || uuid.empty() || uuid.find_first_not_of("0123456789abcdefABCDEF-") != std::string::npos)
        return false;
    for (const auto* extension : {".model", ".nmodel"}) {
        ModelAsset legacy;
        const auto path = artifact_root / "models" / (uuid + extension);
        if (!std::filesystem::is_regular_file(path) || !ModelArtifactReader::read(path, legacy)) continue;
        std::error_code identity_error;
        return legacy.handle == model.handle && legacy.mesh_refs == model.mesh_refs &&
            legacy.material_refs == model.material_refs &&
            std::filesystem::equivalent(legacy.source_path, imported.source_path, identity_error);
    }
    return false;
}

bool stage_model_container(const ModelImportResult& import,
    const std::filesystem::path& path, const ModelSourceMeta& meta,
    ModelImportCommitResult& result, std::string* error) {
    ModelContainerPackage package;
    if (!pack_model_container(*import.model, import.meshes, package, error, template_projection(meta, import))) return false;
    if (import.skeleton && !validate_skeleton_container(*import.skeleton, package.index, error)) return false;
    for (const auto& animation : import.animations)
        if (!import.skeleton || !validate_animation_container(*animation.clip, *import.skeleton, package.index))
            return fail(error, "Animation Clip binding differs from the staged Model/Skeleton");
    if (!package.index.prefab.uuid.empty()) {
        ModelPrefabData decoded;
        if (!decode_model_prefab_data(package.index, decoded, error)) return false;
    }
    const auto write_begin = Clock::now();
    if (!ModelContainerIndexWriter::write(package, path, error)) return false;
    const auto verify_begin = Clock::now();
    result.write_milliseconds += milliseconds(write_begin, verify_begin);
    ModelContainerPackage verified;
    std::vector<std::shared_ptr<MeshAsset>> verified_meshes;
    if (!ModelContainerIndexReader::read(path, verified, error) ||
        !unpack_model_container_meshes(verified, verified_meshes, error)) return false;
    result.verify_milliseconds += milliseconds(verify_begin, Clock::now());
    result.artifact_bytes += std::filesystem::file_size(path);
    ++result.artifact_count;
    return true;
}

} // namespace

namespace sentwin::assets {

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
    if (error) error->clear();
    if (!project_source_path.is_absolute() || !artifact_root.is_absolute() ||
        !registry_path.is_absolute())
        return fail(error, "Model import transaction paths must be absolute");
    if (import_result.source_path.lexically_normal() != project_source_path.lexically_normal())
        return fail(error, "Model import result belongs to a different source path");

    // Competing import jobs cannot derive two new generations from the same
    // sidecar. Registry saves from other services also check the disk version
    // under the Registry's final publication lock.
    static std::mutex import_mutex;
    const std::lock_guard lock(import_mutex);
    const auto total_begin = Clock::now();
    if (!import_result.success || !import_result.validate(error)) return false;
    try {
        const auto meta_path = model_meta_path(project_source_path);
        // Callers constructing a candidate in memory still get commit-time guards.
        const auto input = import_result.input.source_hash.empty() && import_result.input.settings_hash.empty()
            ? snapshot_model_import_input(project_source_path, settings, import_result.material_override_sources)
            : import_result.input;
        const auto registry_hash = read_model_file_fingerprint(registry_path);
        const auto legacy_registry = registry_path.parent_path() / "ArtifactRegistry.nregistry";
        const bool reading_legacy = registry_hash.empty() && registry_path.filename() == "ArtifactRegistry.registry";
        const auto legacy_hash = reading_legacy ? read_model_file_fingerprint(legacy_registry) : std::string{};
        const auto scope_current = [&] {
            return (options.asset_root.empty() ||
                    model_source_is_in_assets(options.asset_root, project_source_path)) &&
                (!options.scope_current || options.scope_current());
        };
        const auto still_current = [&] {
            if (!scope_current())
                return fail(error, "Model import request scope changed or was cancelled");
            if (registry_hash != read_model_file_fingerprint(registry_path) ||
                (reading_legacy && legacy_hash != read_model_file_fingerprint(legacy_registry)))
                return fail(error, "Artifact Registry changed during Model import");
            return validate_model_import_input(project_source_path, settings, input, error);
        };
        if (!still_current()) return false;
        PersistentArtifactRegistry registry;
        if (!registry.load(registry_path, error)) return false;
        ModelSourceMeta old_meta;
        const bool has_meta = std::filesystem::exists(meta_path);
        if (has_meta && !load_model_source_meta(meta_path, old_meta, error))
            return false;
        const bool preserve_legacy_asset_ids = !has_meta &&
            has_legacy_model_without_sidecar(import_result, artifact_root, registry);
        const bool write_container = options.write_model && options.write_meshes;
        const bool preserve_container = !options.write_model && !options.write_meshes &&
            old_meta.model_artifact_version == kModelContainerArtifactFormatVersion;
        const bool migrate_rig = write_container && settings.enable_skinning && !import_result.skins.empty() &&
            !old_meta.model_artifact_uuid.empty() && old_meta.prefab_identities.empty();
        if (write_container && (!import_result.has_deformation || migrate_rig) &&
            !verify_legacy_position_table(old_meta, artifact_root, error, migrate_rig)) return false;
        auto& meta = result.source_meta;
        if (!prepare_model_source_meta(project_source_path, settings, import_result,
                meta, error, write_container || preserve_container, migrate_rig,
                preserve_legacy_asset_ids)) return false;
        if (import_result.skeleton && !write_container)
            return fail(error, "Skeleton publication requires full Model geometry");
        if (!old_meta.skeleton_artifact_uuid.empty()) {
            SkeletonAsset old;
            if (!import_result.skeleton || !ModelArtifactReader::read(artifact_root /
                    model_owned_artifact_path(old_meta, old_meta.skeleton_artifact_uuid, "skeletons", ".skeleton"), old, error))
                return fail(error, "Previous published Skeleton is unavailable");
            const auto& next = *import_result.skeleton;
            const auto bone_identity = [](const auto& skeleton) {
                std::set<std::pair<std::string, std::string>> ids;
                for (const auto& bone : skeleton.bones) ids.emplace(bone.node, bone.parent);
                return ids;
            };
            const auto binding_identity = [](const auto& skeleton) {
                std::map<std::pair<std::string, std::string>, std::vector<std::string>> ids;
                for (const auto& mesh : skeleton.meshes) {
                    auto& bones = ids[{mesh.mesh.uuid, mesh.owner_node}];
                    for (const auto& joint : mesh.joints) bones.push_back(joint.bone);
                }
                return ids;
            };
            if (old.handle != next.handle || old.model != next.model || old.prefab != next.prefab ||
                bone_identity(old) != bone_identity(next) || binding_identity(old) != binding_identity(next))
                return fail(error, "Skeleton reimport could not preserve all stable joint and mesh bindings");
        }
        if (old_meta.source_uuid == meta.source_uuid &&
            sentwin::assets::ArtifactLifecycleState::Deleting == registry.source_state(meta.source_uuid))
            return fail(error, "Model source is being deleted");
        if (write_container || preserve_container) {
            meta.model_artifact_version = kModelContainerArtifactFormatVersion;
            meta.mesh_artifact_version = kModelContainerArtifactFormatVersion;
        }
        meta.generation = generate_asset_uuid();
        const auto relative_generation = std::filesystem::path(kModelGenerationDirectory) / meta.generation;
        auto staged_meta = meta_path;
        staged_meta += ".candidate." + meta.generation;
        CandidateFiles files{artifact_root.parent_path() / "ImportTransactions" / meta.generation,
            artifact_root / relative_generation, staged_meta};
        std::filesystem::create_directories(files.staging);
        auto previous = registry.entries_for_source(meta.source_uuid);
        for (const auto& entry : previous) {
            // A copy of another source's sidecar must not take over its model.
            if (entry.source_path.lexically_normal() == project_source_path.lexically_normal() ||
                !std::filesystem::exists(entry.source_path)) continue;
            // The registry scanner and browser can spell the same path with
            // different case. This must be the same source and sidecar on disk.
            std::error_code identity_error;
            if (!std::filesystem::equivalent(entry.source_path, project_source_path, identity_error) ||
                !std::filesystem::equivalent(model_meta_path(entry.source_path), meta_path, identity_error))
                return fail(error, "Model source UUID is already owned by another source file");
        }
        const auto previous_state = registry.source_state(meta.source_uuid);
        const auto check_identity = [&](const std::string& uuid) {
            if (uuid.empty()) return true;
            const auto* entry = registry.find(uuid);
            const auto* prefab = registry.find_model_prefab(uuid);
            return (!entry || entry->source_uuid == meta.source_uuid) &&
                (!prefab || prefab->source_uuid == meta.source_uuid);
        };
        if (!check_identity(meta.source_uuid) || !check_identity(meta.model_prefab_uuid) ||
            registry.find(meta.model_prefab_uuid))
            return fail(error, "Model source or model Prefab UUID collides with a published asset");
        for (const auto& uuid : meta.mesh_artifact_uuids)
            if (!check_identity(uuid) || registry.find_model_prefab(uuid))
                return fail(error, "Model Mesh UUID collides with a published asset: " + uuid);

        meta.artifact_paths.clear();
        const auto plan = [&](const AssetHandle& handle, bool writing, const char* dir, const char* ext) {
            if (!check_identity(handle.uuid) || registry.find_model_prefab(handle.uuid))
                throw std::runtime_error("Artifact UUID is already owned by another asset: " + handle.uuid);
            if (writing && handle.uuid.find(':') != std::string::npos)
                throw std::runtime_error("Artifact UUID cannot be used as a filename: " + handle.uuid);
            const auto file_name = handle.uuid + ext;
            const auto* entry = registry.find(handle.uuid);
            const auto relative = writing ? relative_generation / file_name
                : entry ? entry->relative_path : model_owned_artifact_path(old_meta, handle.uuid, dir, ext);
            if (!meta.artifact_paths.emplace(handle.uuid, relative).second)
                throw std::runtime_error("Duplicate Artifact UUID in Model import: " + handle.uuid);
            if (!writing && !std::filesystem::is_regular_file(artifact_root / relative))
                throw std::runtime_error("A reused Model Artifact is missing: " + relative.string());
            return files.staging / file_name;
        };
        const auto model_path = plan(import_result.model->handle, options.write_model, "models", ".model");
        if (write_container) {
            if (!stage_model_container(import_result, model_path, meta, result, error)) return false;
        } else if (options.write_model) {
            if (!stage_asset(*import_result.model, model_path, AssetType::Model, result, error)) return false;
        } else if (preserve_container) {
            ModelContainerIndex index;
            if (!ModelContainerIndexReader::read_metadata_only(
                    artifact_root / meta.artifact_paths.at(meta.model_artifact_uuid), index,
                    kMaxModelContainerMetadataBytes, error)) return false;
            const auto expected = template_projection(meta, import_result);
            if (index.model_ref.uuid != meta.model_artifact_uuid || index.prefab.uuid != expected.uuid ||
                index.prefab.node_ids != expected.node_ids || index.prefab.mesh_slots != expected.mesh_slots ||
                index.prefab.diagnostic != expected.diagnostic)
                return fail(error, "Dependencies-only import would change the published model Prefab");
        }
        if (!write_container && !preserve_container)
            for (const auto& asset : import_result.meshes) {
                const auto path = plan(asset->handle, options.write_meshes, "meshes", ".mesh");
                if (options.write_meshes && !stage_asset(*asset, path, AssetType::Mesh, result, error)) return false;
            }
        for (const auto& asset : import_result.materials) {
            const auto path = plan(asset->handle, options.write_materials, "materials", ".material");
            if (options.write_materials && !stage_asset(*asset, path, AssetType::Material, result, error)) return false;
        }
        for (const auto& asset : import_result.textures) {
            const auto path = plan(asset->handle, options.write_textures, "textures", ".texture");
            if (options.write_textures && !stage_asset(*asset, path, AssetType::Texture, result, error)) return false;
        }
        if (import_result.skeleton) {
            const auto& asset = *import_result.skeleton;
            if (!stage_asset(asset, plan(asset.handle, true, "skeletons", ".skeleton"),
                AssetType::Skeleton, result, error)) return false;
        }
        for (const auto& item : import_result.animations) {
            const auto& clip = *item.clip;
            if (!stage_asset(clip, plan(clip.handle, true, "animations", ".animation"),
                AssetType::Animation, result, error)) return false;
        }

        // Preserve no-longer-generated subresources if another source owns a
        // live dependency on them. Other old paths remain readable to readers
        // which already hold the previous Registry snapshot.
        const auto publish_begin = Clock::now();
        auto candidate = registry;
        candidate.update_model_import(meta, import_result);
        for (const auto& entry : previous) {
            if (candidate.find(entry.uuid)) continue;
            const auto dependents = registry.dependents(entry.uuid);
            if (std::ranges::any_of(dependents, [&](const std::string& uuid) {
                    return registry.find(uuid)->source_uuid != meta.source_uuid;
                })) {
                candidate.upsert(entry);
                meta.artifact_paths.emplace(entry.uuid, entry.relative_path);
            }
        }
        using Stage = ModelImportCommitOptions::Stage;
        const auto allowed = [&](Stage stage) {
            return !options.allow_publication || options.allow_publication(stage);
        };
        if (!save_model_source_meta(meta, files.meta, error) || !still_current()) return false;
        if (!allowed(Stage::Artifacts)) return fail(error, "Model Artifact publication rejected");
        std::filesystem::create_directories(files.generation.parent_path());
        std::filesystem::rename(files.staging, files.generation);
        files.generation_installed = true;
        result.publish_milliseconds = milliseconds(publish_begin, Clock::now());

        const auto registry_begin = Clock::now();
        if (!allowed(Stage::Registry)) return fail(error, "Model Registry publication rejected");
        const auto before_meta = [&] {
            // Registry bytes now contain the journal, so validate the input
            // and scope without comparing the old Registry file fingerprint.
            return allowed(Stage::SourceMeta) &&
                scope_current() &&
                validate_model_import_input(project_source_path, settings, input, error);
        };
        const ModelImportPublication publication{meta.source_uuid, meta.generation, meta_path,
            files.meta, std::move(previous), previous_state, before_meta};
        std::string reason;
        if (!candidate.save(registry_path, &reason, still_current, &publication)) {
            if (error && error->empty()) *error = reason;
            return false;
        }
        files.committed = true;
        result.registry_milliseconds = milliseconds(registry_begin, Clock::now());
        result.total_milliseconds = milliseconds(total_begin, Clock::now());
        return true;
    } catch (const std::exception& exception) {
        return fail(error, std::string("Model import transaction failed: ") + exception.what());
    }
}

} // namespace sentwin::assets
