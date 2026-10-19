#include "PersistentArtifactRegistry.h"
#include "../../core/Utf8Path.h"
#include "ArtifactHeader.h"
#include "ModelArtifact.h"
#include "ModelContainerArtifact.h"
#include "../import/ModelSourceMeta.h"

#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <unordered_map>

namespace {

using namespace nexus::assets;

void fail(std::string* error, const std::string& message) {
    if (error) *error = message;
}

std::vector<std::string> material_dependencies(const MaterialAsset& material) {
    std::vector<std::string> result;
    for (const MaterialTextureBinding& binding : material.textures) {
        if (binding.texture_ref.valid()) result.push_back(binding.texture_ref.uuid);
    }
    return result;
}

} // namespace

namespace nexus::assets {

bool PersistentArtifactRegistry::load(
    const std::filesystem::path& path,
    std::string* error) {
    entries_.clear();
    dependents_by_uuid_.clear();
    source_states_.clear();
    std::error_code filesystem_error;
    auto read_path = path;
    if (!std::filesystem::exists(read_path, filesystem_error) &&
        path.filename() == "ArtifactRegistry.registry") {
        // Read legacy projects without changing their Artifact identities.
        // Save still publishes to the caller's canonical .registry path.
        read_path = path.parent_path() / "ArtifactRegistry.nregistry";
    }
    if (!std::filesystem::exists(read_path, filesystem_error)) return true;
    try {
        std::ifstream file(read_path);
        nlohmann::json root;
        file >> root;
        if (root.value("version", 0u) != kVersion ||
            !root.contains("artifacts") || !root["artifacts"].is_array()) {
            throw std::runtime_error("unsupported Registry version or shape");
        }
        for (const nlohmann::json& value : root["artifacts"]) {
            PersistentArtifactEntry entry;
            entry.uuid = value.value("uuid", "");
            entry.type = static_cast<AssetType>(value.value("type", 0u));
            entry.relative_path = nexus::core::path_from_utf8(
                value.value("path", ""));
            entry.source_uuid = value.value("source_uuid", "");
            entry.source_path = nexus::core::path_from_utf8(
                value.value("source_path", ""));
            entry.dependencies =
                value.value("dependencies", std::vector<std::string>{});
            entry.format_version = value.value("format_version", 0u);
            entry.state = static_cast<ArtifactLifecycleState>(
                value.value("state", 0u));
            if (entry.uuid.empty() || entry.type == AssetType::Unknown ||
                entry.relative_path.empty() || entry.source_uuid.empty() ||
                entry.format_version == 0) {
                throw std::runtime_error("Registry contains an invalid entry");
            }
            entries_[entry.uuid] = std::move(entry);
        }
        if (root.contains("sources") && root["sources"].is_array()) {
            for (const nlohmann::json& value : root["sources"]) {
                const std::string source_uuid =
                    value.value("source_uuid", "");
                if (!source_uuid.empty()) {
                    source_states_[source_uuid] =
                        static_cast<ArtifactLifecycleState>(
                            value.value(
                                "state",
                                static_cast<uint8_t>(
                                    ArtifactLifecycleState::Valid)));
                }
            }
        }
        for (const auto& [uuid, entry] : entries_) {
            (void)uuid;
            source_states_.try_emplace(
                entry.source_uuid, entry.state);
        }
        rebuild_reverse_dependencies();
        return true;
    } catch (const std::exception& exception) {
        fail(error, std::string("Cannot load Artifact Registry: ") + exception.what());
        entries_.clear();
        dependents_by_uuid_.clear();
        source_states_.clear();
        return false;
    }
}

bool PersistentArtifactRegistry::save(
    const std::filesystem::path& path,
    std::string* error) const {
    try {
        nlohmann::json artifacts = nlohmann::json::array();
        for (const auto& [uuid, entry] : entries_) {
            (void)uuid;
            artifacts.push_back({
                {"uuid", entry.uuid},
                {"type", static_cast<uint8_t>(entry.type)},
                {"path", nexus::core::path_to_utf8(entry.relative_path)},
                {"source_uuid", entry.source_uuid},
                {"source_path", nexus::core::path_to_utf8(entry.source_path)},
                {"dependencies", entry.dependencies},
                {"format_version", entry.format_version},
                {"state", static_cast<uint8_t>(entry.state)}
            });
        }
        nlohmann::json sources = nlohmann::json::array();
        for (const auto& [source_uuid, state] : source_states_) {
            sources.push_back({
                {"source_uuid", source_uuid},
                {"state", static_cast<uint8_t>(state)}
            });
        }
        nlohmann::json root{
            {"version", kVersion},
            {"artifacts", artifacts},
            {"sources", sources}};
        std::filesystem::create_directories(path.parent_path());
        std::filesystem::path temporary = path;
        temporary += L".tmp";
        std::ofstream file(temporary, std::ios::trunc);
        file << root.dump(2);
        file.close();
        if (!file) throw std::runtime_error("write failed");
        std::error_code filesystem_error;
        std::filesystem::remove(path, filesystem_error);
        filesystem_error.clear();
        std::filesystem::rename(temporary, path, filesystem_error);
        if (filesystem_error) throw std::runtime_error(filesystem_error.message());
        return true;
    } catch (const std::exception& exception) {
        fail(error, std::string("Cannot save Artifact Registry: ") + exception.what());
        return false;
    }
}

void PersistentArtifactRegistry::update_model_import(
    const ModelSourceMeta& meta,
    const ModelImportResult& result) {
    for (auto iterator = entries_.begin(); iterator != entries_.end();) {
        iterator = iterator->second.source_uuid == meta.source_uuid
            ? entries_.erase(iterator)
            : std::next(iterator);
    }
    source_states_[meta.source_uuid] = ArtifactLifecycleState::Valid;
    const auto add = [&](const AssetHandle& handle, AssetType type,
                         std::filesystem::path path,
                         std::vector<std::string> dependencies,
                         uint32_t format_version =
                             kJsonArtifactFormatVersion) {
        entries_[handle.uuid] = {
            handle.uuid, type, std::move(path), meta.source_uuid,
            meta.source_path, std::move(dependencies), format_version,
            ArtifactLifecycleState::Valid};
    };
    std::vector<std::string> model_dependencies;
    if (meta.model_artifact_version <
        kModelContainerArtifactFormatVersion)
      for (const AssetHandle& ref : result.model->mesh_refs)
        model_dependencies.push_back(ref.uuid);
    for (const AssetHandle& ref : result.model->material_refs)
        model_dependencies.push_back(ref.uuid);
    add(result.model->handle, AssetType::Model,
        std::filesystem::path("models") /
            (result.model->handle.uuid + ".model"),
        std::move(model_dependencies), meta.model_artifact_version);
    if (meta.model_artifact_version <
        kModelContainerArtifactFormatVersion)
      for (const auto& mesh : result.meshes) {
        std::vector<std::string> dependencies;
        for (const SubMesh& submesh : mesh->submeshes)
            if (submesh.material_ref.valid())
                dependencies.push_back(submesh.material_ref.uuid);
        add(mesh->handle, AssetType::Mesh,
            std::filesystem::path("meshes") /
                (mesh->handle.uuid + ".mesh"),
            std::move(dependencies), kMeshArtifactFormatVersion);
      }
    for (const auto& material : result.materials)
        add(material->handle, AssetType::Material,
            std::filesystem::path("materials") /
                (material->handle.uuid + ".material"),
            material_dependencies(*material));
    for (const auto& texture : result.textures)
        add(texture->handle, AssetType::Texture,
            std::filesystem::path("textures") /
                (texture->handle.uuid + ".texture"), {},
            kTextureArtifactFormatVersion);
    rebuild_reverse_dependencies();
}

const PersistentArtifactEntry* PersistentArtifactRegistry::find(
    std::string_view uuid) const {
    const auto found = entries_.find(std::string(uuid));
    return found == entries_.end() ? nullptr : &found->second;
}

std::vector<PersistentArtifactEntry>
PersistentArtifactRegistry::entries_for_source(
    std::string_view source_uuid) const {
    std::vector<PersistentArtifactEntry> result;
    for (const auto& [uuid, entry] : entries_) {
        (void)uuid;
        if (entry.source_uuid == source_uuid) result.push_back(entry);
    }
    return result;
}

std::vector<std::string> PersistentArtifactRegistry::dependencies(
    std::string_view uuid) const {
    const PersistentArtifactEntry* entry = find(uuid);
    return entry ? entry->dependencies : std::vector<std::string>{};
}

std::vector<std::string> PersistentArtifactRegistry::dependents(
    std::string_view uuid) const {
    const auto found = dependents_by_uuid_.find(std::string(uuid));
    return found == dependents_by_uuid_.end()
        ? std::vector<std::string>{}
        : std::vector<std::string>(found->second.begin(), found->second.end());
}

std::vector<std::string>
PersistentArtifactRegistry::transitive_dependencies(
    std::string_view uuid) const {
    std::set<std::string> visited;
    std::vector<std::string> pending{std::string(uuid)};
    while (!pending.empty()) {
        const std::string current = std::move(pending.back());
        pending.pop_back();
        const PersistentArtifactEntry* entry = find(current);
        if (!entry) continue;
        for (const std::string& dependency : entry->dependencies) {
            if (visited.insert(dependency).second)
                pending.push_back(dependency);
        }
    }
    return {visited.begin(), visited.end()};
}

bool PersistentArtifactRegistry::is_shared(std::string_view uuid) const {
    const auto found = dependents_by_uuid_.find(std::string(uuid));
    if (found == dependents_by_uuid_.end()) return false;
    std::set<std::string> source_uuids;
    for (const std::string& dependent_uuid : found->second) {
        const PersistentArtifactEntry* dependent = find(dependent_uuid);
        if (dependent) source_uuids.insert(dependent->source_uuid);
    }
    return source_uuids.size() > 1;
}

bool PersistentArtifactRegistry::mark_source_deleting(
    std::string_view source_uuid) {
    if (source_uuid.empty()) return false;
    set_source_state(source_uuid, ArtifactLifecycleState::Deleting);
    return true;
}

size_t PersistentArtifactRegistry::remove_artifacts(
    const std::set<std::string>& uuids) {
    size_t removed = 0;
    for (const std::string& uuid : uuids)
        removed += entries_.erase(uuid);
    if (!uuids.empty()) {
        for (auto& [uuid, entry] : entries_) {
            (void)uuid;
            std::erase_if(
                entry.dependencies,
                [&uuids](const std::string& dependency) {
                    return uuids.contains(dependency);
                });
        }
    }
    rebuild_reverse_dependencies();
    return removed;
}

size_t PersistentArtifactRegistry::remove_artifacts(
    const std::vector<std::string>& uuids) {
    return remove_artifacts(
        std::set<std::string>(uuids.begin(), uuids.end()));
}

bool PersistentArtifactRegistry::mark_source_deleted(
    std::string_view source_uuid) {
    if (source_uuid.empty()) return false;
    set_source_state(source_uuid, ArtifactLifecycleState::Deleted);
    return true;
}

bool PersistentArtifactRegistry::mark_source_missing(
    std::string_view source_uuid) {
    if (source_uuid.empty()) return false;
    set_source_state(source_uuid, ArtifactLifecycleState::SourceMissing);
    return true;
}

bool PersistentArtifactRegistry::apply_delete_result(
    const ModelAssetDeletionResult& result) {
    if (result.source_uuid.empty()) return false;
    std::vector<PersistentArtifactEntry> preserved;
    for (const auto& uuid : result.preserved_shared_artifact_uuids)
        if (const auto* entry = find(uuid)) preserved.push_back(*entry);
    mark_source_deleting(result.source_uuid);
    std::set<std::string> removed(
        result.deleted_artifact_uuids.begin(),
        result.deleted_artifact_uuids.end());
    if (!result.model_artifact_uuid.empty())
        removed.insert(result.model_artifact_uuid);
    remove_artifacts(removed);
    const bool deleted = mark_source_deleted(result.source_uuid);
    // Preserve per-artifact usability without clearing the source tombstone.
    for (auto& entry : preserved) entries_[entry.uuid] = std::move(entry);
    rebuild_reverse_dependencies();
    return deleted;
}

std::optional<ArtifactLifecycleState>
PersistentArtifactRegistry::source_state(
    std::string_view source_uuid) const {
    const auto found = source_states_.find(std::string(source_uuid));
    if (found != source_states_.end()) return found->second;
    for (const auto& [uuid, entry] : entries_) {
        (void)uuid;
        if (entry.source_uuid == source_uuid) return entry.state;
    }
    return std::nullopt;
}

void PersistentArtifactRegistry::remove(
    const std::set<std::string>& uuids) {
    remove_artifacts(uuids);
}

void PersistentArtifactRegistry::upsert(
    PersistentArtifactEntry entry) {
    source_states_[entry.source_uuid] = entry.state;
    entries_[entry.uuid] = std::move(entry);
    rebuild_reverse_dependencies();
}

bool PersistentArtifactRegistry::reconcile(
    const std::filesystem::path& artifact_root,
    std::string* error) {
    std::error_code filesystem_error;
    for (auto& [uuid, entry] : entries_) {
        (void)uuid;
        const bool artifact_exists = std::filesystem::exists(
            artifact_root / entry.relative_path, filesystem_error);
        if (filesystem_error) {
            fail(error, filesystem_error.message());
            return false;
        }
        const bool source_exists = !entry.source_path.empty() &&
            std::filesystem::exists(
                entry.source_path, filesystem_error);
        if (filesystem_error) {
            fail(error, filesystem_error.message());
            return false;
        }
        entry.state = !artifact_exists
            ? ArtifactLifecycleState::ArtifactMissing
            : entry.state == ArtifactLifecycleState::Orphaned
                ? ArtifactLifecycleState::Orphaned
            : entry.state == ArtifactLifecycleState::ImportFailed
                ? ArtifactLifecycleState::ImportFailed
            : !source_exists
                ? ArtifactLifecycleState::SourceMissing
                : ArtifactLifecycleState::Valid;
        source_states_[entry.source_uuid] = entry.state;
    }
    return true;
}

bool PersistentArtifactRegistry::repair_from_disk(
    const std::filesystem::path& asset_root,
    const std::filesystem::path& artifact_root,
    std::string* error,
    std::optional<std::filesystem::file_time_type> dependency_cache_cutoff) {
    last_dependency_rebuild_count_ = 0;
    std::unordered_map<std::string, std::pair<std::string,
        std::filesystem::path>> ownership;
    std::error_code filesystem_error;
    if (std::filesystem::exists(asset_root, filesystem_error)) {
        for (const auto& item : std::filesystem::recursive_directory_iterator(
                 asset_root,
                 std::filesystem::directory_options::skip_permission_denied,
                 filesystem_error)) {
            if (!item.is_regular_file() ||
                item.path().extension() != ".meta") continue;
            ModelSourceMeta meta;
            if (!load_model_source_meta(item.path(), meta, nullptr)) continue;
            const auto own = [&](const std::string& uuid) {
                if (!uuid.empty())
                    ownership[uuid] = {meta.source_uuid, meta.source_path};
            };
            own(meta.model_artifact_uuid);
            for (const auto& uuid : meta.mesh_artifact_uuids) own(uuid);
            for (const auto& uuid : meta.material_artifact_uuids) own(uuid);
            for (const auto& uuid : meta.texture_artifact_uuids) own(uuid);
        }
    }

    std::set<std::string> discovered;
    if (std::filesystem::exists(artifact_root, filesystem_error)) {
        for (const auto& item : std::filesystem::recursive_directory_iterator(
                 artifact_root,
                 std::filesystem::directory_options::skip_permission_denied,
                 filesystem_error)) {
            if (!item.is_regular_file()) continue;
            ArtifactIdentity identity;
            if (!read_artifact_identity(item.path(), identity, nullptr))
                continue;
            discovered.insert(identity.uuid);
            PersistentArtifactEntry entry;
            bool reuse_dependencies = false;
            if (const PersistentArtifactEntry* previous = find(identity.uuid)) {
                entry = *previous;
                std::error_code time_error;
                const auto modified = std::filesystem::last_write_time(item.path(), time_error);
                reuse_dependencies = dependency_cache_cutoff && !time_error &&
                    modified <= *dependency_cache_cutoff &&
                    previous->type == identity.header.asset_type &&
                    previous->format_version == identity.header.format_version &&
                    previous->relative_path == std::filesystem::relative(item.path(), artifact_root) &&
                    (previous->state == ArtifactLifecycleState::Valid ||
                     previous->state == ArtifactLifecycleState::SourceMissing ||
                     previous->state == ArtifactLifecycleState::Orphaned);
            }
            entry.uuid = identity.uuid;
            entry.type = identity.header.asset_type;
            entry.relative_path =
                std::filesystem::relative(item.path(), artifact_root);
            entry.format_version = identity.header.format_version;
            entry.state = ArtifactLifecycleState::Valid;
            if (const auto owner = ownership.find(identity.uuid);
                owner != ownership.end()) {
                entry.source_uuid = owner->second.first;
                entry.source_path = owner->second.second;
            } else if (entry.source_uuid.empty() ||
                       entry.source_uuid == "orphan") {
                entry.source_uuid = "orphan";
                entry.state = ArtifactLifecycleState::Orphaned;
            }
            if (reuse_dependencies) {
                // Registry dependencies are an index cache, not payload validation.
                // Actual background readers still validate payload/range checksums.
                entries_[entry.uuid] = std::move(entry);
                continue;
            }
            ++last_dependency_rebuild_count_;
            entry.dependencies.clear();
            std::string read_error;
            if (entry.type == AssetType::Model) {
                if (identity.header.format_version ==
                    kModelContainerArtifactFormatVersion) {
                    ModelContainerIndex container;
                    if (ModelContainerIndexReader::read(
                            item.path(), container, &read_error))
                        for (const auto& ref : container.material_refs)
                            entry.dependencies.push_back(ref.uuid);
                } else {
                    ModelAsset asset;
                    if (ModelArtifactReader::read(
                            item.path(), asset, &read_error)) {
                        for (const auto& ref : asset.mesh_refs)
                            entry.dependencies.push_back(ref.uuid);
                        for (const auto& ref : asset.material_refs)
                            entry.dependencies.push_back(ref.uuid);
                    }
                }
            } else if (entry.type == AssetType::Mesh) {
                MeshAsset asset;
                if (ModelArtifactReader::read(item.path(), asset, &read_error))
                    for (const auto& submesh : asset.submeshes)
                        if (submesh.material_ref.valid())
                            entry.dependencies.push_back(
                                submesh.material_ref.uuid);
            } else if (entry.type == AssetType::Material) {
                MaterialAsset asset;
                if (ModelArtifactReader::read(item.path(), asset, &read_error))
                    entry.dependencies = material_dependencies(asset);
            }
            entries_[entry.uuid] = std::move(entry);
        }
    }
    if (filesystem_error) {
        fail(error, filesystem_error.message());
        return false;
    }
    for (auto& [uuid, entry] : entries_) {
        if (!discovered.contains(uuid))
            entry.state = ArtifactLifecycleState::ArtifactMissing;
        source_states_[entry.source_uuid] = entry.state;
    }
    rebuild_reverse_dependencies();
    return reconcile(artifact_root, error);
}

size_t PersistentArtifactRegistry::clean_unused(
    const std::filesystem::path& artifact_root,
    std::vector<std::filesystem::path>* removed_paths) {
    std::set<std::string> removable;
    for (const auto& [uuid, entry] : entries_) {
        if ((entry.state == ArtifactLifecycleState::Orphaned ||
             entry.state == ArtifactLifecycleState::ArtifactMissing) &&
            dependents(uuid).empty()) {
            removable.insert(uuid);
        }
    }
    size_t removed = 0;
    for (const std::string& uuid : removable) {
        const auto found = entries_.find(uuid);
        if (found == entries_.end()) continue;
        std::error_code error;
        const std::filesystem::path path =
            artifact_root / found->second.relative_path;
        const bool exists = std::filesystem::exists(path, error);
        if ((!exists && !error) ||
            (exists && std::filesystem::remove(path, error))) {
            if (removed_paths) removed_paths->push_back(path);
            ++removed;
        }
    }
    remove(removable);
    std::error_code scan_error;
    if (std::filesystem::exists(artifact_root, scan_error)) {
        for (const auto& item :
             std::filesystem::recursive_directory_iterator(
                 artifact_root,
                 std::filesystem::directory_options::skip_permission_denied,
                 scan_error)) {
            if (!item.is_regular_file()) continue;
            const AssetType type = asset_type_from_extension(
                item.path().extension().string());
            if (type != AssetType::Model && type != AssetType::Mesh &&
                type != AssetType::Material && type != AssetType::Texture &&
                type != AssetType::Skeleton &&
                type != AssetType::Animation) {
                continue;
            }
            ArtifactIdentity identity;
            if (read_artifact_identity(item.path(), identity, nullptr))
                continue;
            std::error_code remove_error;
            if (std::filesystem::remove(item.path(), remove_error)) {
                if (removed_paths) removed_paths->push_back(item.path());
                ++removed;
            }
        }
    }
    return removed;
}

void PersistentArtifactRegistry::update_source_path(
    std::string_view source_uuid,
    const std::filesystem::path& source_path) {
    for (auto& [uuid, entry] : entries_) {
        (void)uuid;
        if (entry.source_uuid == source_uuid)
            entry.source_path = source_path.lexically_normal();
    }
}

void PersistentArtifactRegistry::set_source_state(
    std::string_view source_uuid,
    ArtifactLifecycleState state) {
    if (source_uuid.empty()) return;
    source_states_[std::string(source_uuid)] = state;
    for (auto& [uuid, entry] : entries_) {
        (void)uuid;
        if (entry.source_uuid == source_uuid)
            entry.state = state;
    }
}

void PersistentArtifactRegistry::rebuild_reverse_dependencies() {
    dependents_by_uuid_.clear();
    for (const auto& [uuid, entry] : entries_) {
        for (const std::string& dependency : entry.dependencies)
            dependents_by_uuid_[dependency].insert(uuid);
    }
}

} // namespace nexus::assets
