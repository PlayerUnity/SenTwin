#include "PersistentArtifactRegistry.h"
#include "../../core/Utf8Path.h"
#include "ArtifactHeader.h"
#include "ModelArtifact.h"
#include "ModelContainerArtifact.h"
#include "../import/ModelSourceMeta.h"
#include "../RegistryDiagnostics.h"

#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <unordered_map>
#include <chrono>
#include <mutex>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace {
using json = nlohmann::json;

json prefab_summary_row(const sentwin::assets::ModelPrefabSummary& summary) {
    return {{"uuid", summary.uuid}, {"counts", summary.counts}, {"diagnostic", summary.diagnostic}};
}

sentwin::assets::ModelPrefabSummary read_prefab_summary(const json& row) {
    if (const auto it = row.find("model_prefab"); it != row.end())
        return {it->at("uuid"), it->at("counts"), it->at("diagnostic")};
    return {};
}

json artifact_row(const sentwin::assets::PersistentArtifactEntry& entry) {
    return {{"uuid", entry.uuid}, {"type", static_cast<uint8_t>(entry.type)},
        {"path", sentwin::core::path_to_utf8(entry.relative_path)}, {"source_uuid", entry.source_uuid},
        {"source_path", sentwin::core::path_to_utf8(entry.source_path)}, {"dependencies", entry.dependencies},
        {"format_version", entry.format_version}, {"state", static_cast<uint8_t>(entry.state)},
        {"model_prefab", prefab_summary_row(entry.model_prefab)}, {"model_generation", entry.model_generation}};
}


using namespace sentwin::assets;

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

namespace sentwin::assets {

namespace {
nlohmann::json registry_rows(const AssetRegistry& registry) {
    auto rows = nlohmann::json::array();
    for (const auto& entry : registry.entries()) rows.push_back({{"uuid",entry.handle.uuid},
        {"type",static_cast<uint8_t>(entry.type)}, {"path",core::path_to_utf8(entry.relative_path)},
        {"bytes",entry.file_size}, {"modified",entry.last_write_time.time_since_epoch().count()}, {"missing",entry.missing}});
    return rows;
}
void read_registry_rows(const nlohmann::json& rows, AssetRegistry& registry) {
    if (!rows.is_array()) throw std::runtime_error("Invalid startup identity table");
    for (const auto& row : rows) {
        AssetRegistryEntry entry; entry.handle.uuid=row.at("uuid");
        const auto type=row.at("type").get<unsigned>();
        if (!type || type>static_cast<unsigned>(AssetType::Environment) || !row.at("bytes").is_number_unsigned())
            throw std::runtime_error("Invalid startup identity fields");
        entry.type=static_cast<AssetType>(type); entry.relative_path=core::path_from_utf8(row.at("path").get<std::string>());
        entry.file_size=row.at("bytes"); entry.last_write_time=std::filesystem::file_time_type(std::filesystem::file_time_type::duration(row.at("modified").get<int64_t>()));
        entry.missing=row.value("missing",false); std::string error;
        if (registry.register_asset(std::move(entry),&error)!=AssetRegistrationResult::Added) throw std::runtime_error("Invalid startup index: "+error);
    }
}
}

bool PersistentArtifactRegistry::load(
    const std::filesystem::path& path,
    std::string* error) {
    entries_.clear();
    dependents_by_uuid_.clear();
    source_states_.clear();
    index_complete_=false; indexed_sources_.clear(); indexed_artifacts_.clear(); indexed_files_.clear();
    indexed_project_uuid_.clear(); indexed_clock_.clear(); indexed_asset_root_.clear(); indexed_artifact_root_.clear();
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
        diagnostics::count(diagnostics::Work::FileOpenAttempts);
        std::ifstream file(read_path);
        nlohmann::json root;
        file >> root;
        file.close();
        const auto version=root.value("version",0u);
        if ((version != 1 && version != kVersion) ||
            !root.contains("artifacts") || !root["artifacts"].is_array()) {
            throw std::runtime_error("unsupported Registry version or shape");
        }
        std::string pending_source;
        bool pending_committed = true;
        const auto pending = root.find("model_publication");
        if (pending != root.end()) {
            pending_source = pending->at("source_uuid").get<std::string>();
            ModelSourceMeta meta;
            pending_committed = load_model_source_meta(
                core::path_from_utf8(pending->at("meta").get<std::string>()), meta, nullptr) &&
                meta.source_uuid == pending_source &&
                meta.generation == pending->at("generation").get<std::string>();
        }
        const auto load_entry = [&](const json& value) {
            PersistentArtifactEntry entry;
            entry.uuid = value.value("uuid", "");
            const auto raw_type=value.value("type",0u),raw_state=value.value("state",0u);
            if(!raw_type || raw_type>static_cast<unsigned>(AssetType::Environment) || raw_state>static_cast<unsigned>(ArtifactLifecycleState::Deleted))
                throw std::runtime_error("Invalid Artifact type/lifecycle state");
            entry.type = static_cast<AssetType>(raw_type);
            entry.relative_path = sentwin::core::path_from_utf8(
                value.value("path", ""));
            entry.source_uuid = value.value("source_uuid", "");
            entry.source_path = sentwin::core::path_from_utf8(
                value.value("source_path", ""));
            entry.dependencies =
                value.value("dependencies", std::vector<std::string>{});
            entry.format_version = value.value("format_version", 0u);
            entry.state = static_cast<ArtifactLifecycleState>(raw_state);
            entry.model_prefab = read_prefab_summary(value);
            entry.model_generation = value.value("model_generation", "");
            if (entry.uuid.empty() || entry.type == AssetType::Unknown ||
                entry.relative_path.empty() || entry.source_uuid.empty() ||
                entry.format_version == 0 || entry.relative_path.is_absolute() || entry.relative_path.has_root_name() ||
                std::any_of(entry.relative_path.begin(),entry.relative_path.end(),[](const auto& part){return part=="..";}) ||
                static_cast<unsigned>(entry.type)>static_cast<unsigned>(AssetType::Environment) ||
                static_cast<unsigned>(entry.state)>static_cast<unsigned>(ArtifactLifecycleState::Deleted) || entries_.contains(entry.uuid)) {
                throw std::runtime_error("Registry contains an invalid entry");
            }
            entries_[entry.uuid] = std::move(entry);
        };
        for (const json& value : root["artifacts"]) {
            if (pending_committed || value.at("source_uuid").get<std::string>() != pending_source)
                load_entry(value);
        }
        if (!pending_committed) {
            for (const json& value : pending->at("previous")) load_entry(value);
        }
        if (root.contains("sources") && root["sources"].is_array()) {
            for (const nlohmann::json& value : root["sources"]) {
                const std::string source_uuid =
                    value.value("source_uuid", "");
                if (!source_uuid.empty()) {
                    if(value.value("state",0u)>static_cast<unsigned>(ArtifactLifecycleState::Deleted))
                        throw std::runtime_error("Invalid source lifecycle state");
                    source_states_[source_uuid] =
                        static_cast<ArtifactLifecycleState>(
                            value.value(
                                "state",
                                static_cast<uint8_t>(
                                    ArtifactLifecycleState::Valid)));
                }
            }
        }
        if (!pending_committed) {
            if (const auto& state = pending->at("previous_state"); !state.is_null())
                source_states_[pending_source] = state.get<ArtifactLifecycleState>();
            else
                source_states_.erase(pending_source);
        }
        for (const auto& [uuid, entry] : entries_) {
            (void)uuid;
            source_states_.try_emplace(
                entry.source_uuid, entry.state);
        }
        rebuild_reverse_dependencies();
        if (version==kVersion && root.contains("startup_index")) {
            const auto& cached=root.at("startup_index");
            if (cached.at("schema")!=1) throw std::runtime_error("Unsupported startup index schema");
            indexed_project_uuid_=cached.at("project_uuid"); indexed_clock_=cached.at("clock");
            indexed_asset_root_=core::path_from_utf8(cached.at("assets_root").get<std::string>());
            indexed_artifact_root_=core::path_from_utf8(cached.at("artifact_root").get<std::string>());
            read_registry_rows(cached.at("sources"),indexed_sources_); read_registry_rows(cached.at("identities"),indexed_artifacts_);
            for (const auto& item:cached.at("files")) {
                const auto key=item.at("key").get<std::string>();
                const auto relative=core::path_from_utf8(key.size()>2?key.substr(2):"");
                if (key.size()<3 || (key[0]!='s' && key[0]!='m' && key[0]!='a') || key[1]!='/' ||
                    relative.empty() || relative.is_absolute() || relative.has_root_name() || relative=="." ||
                    std::any_of(relative.begin(),relative.end(),[](const auto& part){return part=="..";}) || indexed_files_.contains(key))
                    throw std::runtime_error("Invalid startup fingerprint path");
                RegistryFileFingerprint f; f.bytes=item.at("bytes");f.modified=item.at("modified");
                if(!item.at("bytes").is_number_unsigned() || !item.at("modified").is_number_integer() ||
                    (item.contains("meta_bytes") && !item.at("meta_bytes").is_number_unsigned()) ||
                    (item.contains("meta_modified") && !item.at("meta_modified").is_number_integer()))
                    throw std::runtime_error("Invalid startup fingerprint numbers");
                f.meta_bytes=item.value("meta_bytes",uint64_t{}); f.meta_modified=item.value("meta_modified",int64_t{});
                f.uuid=item.value("uuid",std::string{}); f.source_uuid=item.value("source_uuid",std::string{});
                f.content_hash=item.value("hash",std::string{});f.format_version=item.value("format",0u);
                f.owned_artifacts=item.value("owned",std::vector<std::string>{});f.valid=item.value("valid",true);
                f.model_prefab = read_prefab_summary(item);
                f.model_generation = item.value("model_generation", "");
                if (auto paths = item.find("model_paths"); paths != item.end())
                    for (const auto& [uuid, stored] : paths->items())
                        f.model_artifact_paths.emplace(uuid, core::path_from_utf8(stored.get<std::string>()));
                indexed_files_.emplace(key,std::move(f));
            }
            index_complete_=cached.at("complete").get<bool>();
        }
        return true;
    } catch (const std::exception& exception) {
        fail(error, std::string("Cannot load Artifact Registry: ") + exception.what());
        entries_.clear();
        dependents_by_uuid_.clear();
        source_states_.clear();
        index_complete_=false; indexed_sources_.clear(); indexed_artifacts_.clear(); indexed_files_.clear();
        return false;
    }
}

bool PersistentArtifactRegistry::save(
    const std::filesystem::path& path,
    std::string* error, const std::function<bool()>& can_publish,
    const ModelImportPublication* model_import) const {
    std::filesystem::path temporary, backup, journal;
    try {
        if (can_publish && !can_publish()) throw std::runtime_error("Registry publication cancelled");
        nlohmann::json artifacts = nlohmann::json::array();
        for (const auto& [uuid, entry] : entries_) {
            (void)uuid;
            artifacts.push_back(artifact_row(entry));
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
        if (index_complete_) {
            auto files=nlohmann::json::array();
            for (const auto& [key,f]:indexed_files_) {
                auto paths = json::object();
                for (const auto& [uuid, value] : f.model_artifact_paths)
                    paths[uuid] = core::path_to_utf8(value);
                files.push_back({{"key",key},{"bytes",f.bytes},{"modified",f.modified},
                {"meta_bytes",f.meta_bytes},{"meta_modified",f.meta_modified},{"uuid",f.uuid},{"source_uuid",f.source_uuid},
                {"hash",f.content_hash},{"format",f.format_version},{"owned",f.owned_artifacts},{"valid",f.valid},
                {"model_paths",std::move(paths)},{"model_prefab",prefab_summary_row(f.model_prefab)},{"model_generation",f.model_generation}});
            }
            root["startup_index"]={{"schema",1},{"complete",true},{"project_uuid",indexed_project_uuid_},{"clock",indexed_clock_},
                {"assets_root",core::path_to_utf8(indexed_asset_root_)},{"artifact_root",core::path_to_utf8(indexed_artifact_root_)},
                {"sources",registry_rows(indexed_sources_)},{"identities",registry_rows(indexed_artifacts_)},{"files",std::move(files)}};
        }
        std::filesystem::create_directories(path.parent_path());
        const auto writable=[](const auto& target) {
            const auto permissions=std::filesystem::status(target).permissions();
            return (permissions & (std::filesystem::perms::owner_write|std::filesystem::perms::group_write|std::filesystem::perms::others_write))!=std::filesystem::perms::none;
        };
        if(!writable(path.parent_path()) || (std::filesystem::exists(path) && (!writable(path) || std::filesystem::is_symlink(path))))
            throw std::runtime_error("Registry destination is read-only or a symbolic link");
        static std::atomic_uint64_t sequence{0}; temporary=path;
        temporary += ".tmp."+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+"."+std::to_string(++sequence);
        diagnostics::count(diagnostics::Work::FileWriteOpenAttempts);
        std::ofstream file(temporary, std::ios::trunc);
        file << root.dump(2);
        file.close();
        if (!file) throw std::runtime_error("write failed");
        if (model_import) {
            journal = temporary; journal += ".journal";
            auto previous = json::array();
            for (const auto& entry : model_import->previous)
                previous.push_back(artifact_row(entry));
            root["model_publication"] = {{"source_uuid", model_import->source_uuid},
                {"generation", model_import->generation}, {"meta", core::path_to_utf8(model_import->meta_path)},
                {"previous", std::move(previous)},
                {"previous_state", model_import->previous_state
                    ? json(static_cast<uint8_t>(*model_import->previous_state)) : json(nullptr)}};
            std::ofstream pending_file(journal, std::ios::trunc);
            pending_file << root.dump(2);
            pending_file.close();
            if (!pending_file) throw std::runtime_error("Cannot stage Model Registry journal");
        }
        // Serialize only the final guard+atomic replacement, not JSON building,
        // disk enumeration or live Registry access. An import's save cannot
        // slip between a background result's file-version check and rename.
        static std::mutex publication_mutex;
        const std::lock_guard publication_lock(publication_mutex);
        if (can_publish && !can_publish()) throw std::runtime_error("Registry publication cancelled");
        if (model_import) {
            const bool existed = std::filesystem::exists(path);
            if (existed) {
                backup = temporary; backup += ".backup";
                std::filesystem::copy_file(path, backup);
            }
            std::string reason;
            if (!replace_model_import_file(journal, path, &reason))
                throw std::runtime_error(reason);
            bool meta_committed = false;
            try {
                if (!model_import->can_publish_meta || model_import->can_publish_meta())
                    meta_committed = replace_model_import_file(
                        model_import->staged_meta, model_import->meta_path, &reason);
            } catch (const std::exception& exception) {
                reason = exception.what();
            } catch (...) {
                reason = "Unknown error during model metadata publication";
            }
            if (!meta_committed) {
                std::string restore_reason;
                std::error_code remove_error;
                if (existed) {
                    if (!replace_model_import_file(backup, path, &restore_reason))
                        reason += " (previous Registry entries retained in journal: " + restore_reason + ")";
                } else {
                    std::filesystem::remove(path, remove_error);
                }
                throw std::runtime_error(reason.empty() ? "Model .meta publication rejected" : reason);
            }
            // Optional compaction. The committed journal is already readable
            // and recoverable if this replacement cannot be made.
            replace_model_import_file(temporary, path, nullptr);
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            if (!backup.empty()) std::filesystem::remove(backup, ignored);
            return true;
        }
        std::error_code filesystem_error;
#ifdef _WIN32
        if (!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("Atomic Registry replacement failed: "+std::to_string(GetLastError()));
#else
        std::filesystem::rename(temporary, path, filesystem_error);
        if (filesystem_error) throw std::runtime_error(filesystem_error.message());
#endif
        return true;
    } catch (const std::exception& exception) {
        std::error_code ignored;if(!temporary.empty())std::filesystem::remove(temporary,ignored);
        if (!journal.empty()) std::filesystem::remove(journal, ignored);
        if (!backup.empty()) std::filesystem::remove(backup, ignored);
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
    index_complete_ = false;
    const auto add = [&](const AssetHandle& handle, AssetType type,
                         std::filesystem::path path,
                         std::vector<std::string> dependencies,
                         uint32_t format_version =
                             kJsonArtifactFormatVersion) {
        entries_[handle.uuid] = {
            handle.uuid, type, meta.artifact_paths.contains(handle.uuid)
                ? meta.artifact_paths.at(handle.uuid) : std::move(path), meta.source_uuid,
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
    if (!meta.skeleton_artifact_uuid.empty()) {
        model_dependencies.push_back(meta.skeleton_artifact_uuid);
        add({meta.skeleton_artifact_uuid}, AssetType::Skeleton, std::filesystem::path("skeletons") /
            (meta.skeleton_artifact_uuid + ".skeleton"), {}, kBinaryArtifactFormatVersion);
    }
    for (const auto& ref : result.model->animation_refs) {
        model_dependencies.push_back(ref.uuid);
        add(ref, AssetType::Animation, std::filesystem::path("animations") / (ref.uuid + ".animation"),
            {meta.skeleton_artifact_uuid}, kBinaryArtifactFormatVersion);
    }
    for (const auto& [source, target] : result.model->material_remaps)
        if (!target.empty() && std::find(model_dependencies.begin(), model_dependencies.end(), target) == model_dependencies.end())
            model_dependencies.push_back(target);
    add(result.model->handle, AssetType::Model,
        std::filesystem::path("models") /
            (result.model->handle.uuid + ".model"),
        std::move(model_dependencies), meta.model_artifact_version);
    auto& owner = entries_.at(result.model->handle.uuid);
    owner.model_prefab = meta.prefab_summary();
    owner.model_generation = meta.generation;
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

const PersistentArtifactEntry* PersistentArtifactRegistry::find_model_prefab(std::string_view uuid) const {
    if (uuid.empty()) return nullptr;
    for (const auto& [id, entry] : entries_)
        if (entry.type == AssetType::Model && entry.state == ArtifactLifecycleState::Valid &&
            !entry.model_generation.empty() && entry.model_prefab.uuid == uuid)
            return &entry;
    return nullptr;
}

bool PersistentArtifactRegistry::read_model_prefab(
    std::string_view uuid, const std::filesystem::path& artifact_root,
    ModelContainerIndex& index, std::string* error) const {
    const auto* entry = find_model_prefab(uuid);
    if (!entry || !ModelContainerIndexReader::read_metadata_only(
            artifact_root / entry->relative_path, index, kMaxModelContainerMetadataBytes, error)) {
        if (!entry) fail(error, "Read-only model Prefab is missing from the Artifact Registry");
        return false;
    }
    if (index.model_ref.uuid != entry->uuid || index.prefab.uuid != uuid) {
        fail(error, "Model Prefab identity does not match the published Artifact");
        return false;
    }
    return true;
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

std::set<std::string> PersistentArtifactRegistry::removable_artifacts_for_sources(
    const std::set<std::string>& source_uuids) const {
    std::set<std::string> removable;
    for (const auto& [uuid, entry] : entries_)
        if (source_uuids.contains(entry.source_uuid)) removable.insert(uuid);

    std::vector<std::string> preserved;
    for (const auto& uuid : removable) {
        const auto dependents = dependents_by_uuid_.find(uuid);
        if (dependents != dependents_by_uuid_.end() &&
            std::ranges::any_of(dependents->second, [&](const auto& dependent) {
                return !removable.contains(dependent);
            })) preserved.push_back(uuid);
    }
    while (!preserved.empty()) {
        const auto uuid = std::move(preserved.back());
        preserved.pop_back();
        if (!removable.erase(uuid)) continue;
        const auto& dependencies = entries_.at(uuid).dependencies;
        preserved.insert(preserved.end(), dependencies.begin(), dependencies.end());
    }
    return removable;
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
        diagnostics::count(diagnostics::Work::FilesystemProbes,1+!entry.source_path.empty());
        const bool artifact_exists = std::filesystem::exists(
            artifact_root / entry.relative_path, filesystem_error);
        if (filesystem_error) {
            fail(error, filesystem_error.message());
            return false;
        }
        const bool source_exists = (entry.source_path.empty() && entry.source_uuid==entry.uuid) || (!entry.source_path.empty() &&
            std::filesystem::exists(
                entry.source_path, filesystem_error));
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
    std::map<std::string, std::filesystem::path> selected;
    std::map<std::string, std::pair<ModelPrefabSummary, std::string>> model_prefabs;
    std::set<std::filesystem::path> selected_paths;
    std::set<std::string> model_sources, prefab_uuids;
    std::error_code filesystem_error;
    if (std::filesystem::exists(asset_root, filesystem_error)) {
        for (const auto& item : std::filesystem::recursive_directory_iterator(
                 asset_root,
                 std::filesystem::directory_options::skip_permission_denied,
                 filesystem_error)) {
            diagnostics::count(diagnostics::Work::SourceFilesVisited);
            if (!item.is_regular_file() ||
                item.path().extension() != ".meta") continue;
            ModelSourceMeta meta;
            if (!load_model_source_meta(item.path(), meta, nullptr)) continue;
            if (!model_sources.insert(meta.source_uuid).second ||
                (!meta.model_prefab_uuid.empty() && !prefab_uuids.insert(meta.model_prefab_uuid).second)) {
                fail(error, "Duplicate Model source or Prefab UUID in project sidecars");
                return false;
            }
            auto source = item.path();
            source.replace_extension();
            const auto own = [&](const std::string& uuid) {
                if (!uuid.empty())
                    ownership[uuid] = {meta.source_uuid, source};
            };
            own(meta.model_artifact_uuid);
            own(meta.skeleton_artifact_uuid);
            if (const auto clips = meta.prefab_identities.find("animations"); clips != meta.prefab_identities.end())
                for (const auto& clip : clips->second) own(clip.id);
            for (const auto& uuid : meta.mesh_artifact_uuids) own(uuid);
            for (const auto& uuid : meta.material_artifact_uuids) own(uuid);
            for (const auto& uuid : meta.texture_artifact_uuids) own(uuid);
            for (const auto& [uuid, relative] : meta.artifact_paths) {
                own(uuid);
                if (!selected.emplace(uuid, relative).second) {
                    fail(error, "Duplicate Model Artifact ownership in project sidecars: " + uuid);
                    return false;
                }
                selected_paths.insert(relative);
            }
            model_prefabs[meta.model_artifact_uuid] = {meta.prefab_summary(), meta.generation};
        }
    }
    for (const auto& [uuid, entry] : entries_)
        if (!selected.contains(uuid) && entry.type != AssetType::Model &&
            source_state(entry.source_uuid) == ArtifactLifecycleState::Deleted &&
            entry.state == ArtifactLifecycleState::Valid) {
            selected.emplace(uuid, entry.relative_path);
            selected_paths.insert(entry.relative_path);
        }

    std::set<std::string> discovered;
    if (std::filesystem::exists(artifact_root, filesystem_error)) {
        for (const auto& item : std::filesystem::recursive_directory_iterator(
                 artifact_root,
                 std::filesystem::directory_options::skip_permission_denied,
                 filesystem_error)) {
            if (!item.is_regular_file()) continue;
            const auto relative = item.path().lexically_relative(artifact_root);
            if (*relative.begin() == kModelGenerationDirectory && !selected_paths.contains(relative))
                continue;
            diagnostics::count(diagnostics::Work::ArtifactFilesVisited);
            ArtifactIdentity identity;
            if (!read_artifact_identity(item.path(), identity, nullptr))
                continue;
            if (const auto path = selected.find(identity.uuid);
                path != selected.end() && path->second != relative) continue;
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
            if (auto model = model_prefabs.find(entry.uuid); model != model_prefabs.end()) {
                entry.model_prefab = model->second.first;
                entry.model_generation = model->second.second;
            }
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
            diagnostics::count(diagnostics::Work::DependencyDecodes);
            entry.dependencies.clear();
            std::string read_error;
            if (entry.type == AssetType::Model) {
                if (identity.header.format_version ==
                    kModelContainerArtifactFormatVersion) {
                    ModelContainerIndex container;
                    if (ModelContainerIndexReader::read_metadata_only(
                            item.path(), container, kMaxModelContainerMetadataBytes, &read_error)) {
                        if (entry.model_prefab.uuid != container.prefab.uuid) {
                            entry.model_prefab.uuid.clear();
                            entry.state = ArtifactLifecycleState::ImportFailed;
                        }
                        for (const auto& ref : container.material_refs)
                            entry.dependencies.push_back(ref.uuid);
                        if (container.skeleton_ref.valid()) entry.dependencies.push_back(container.skeleton_ref.uuid);
                        for (const auto& clip : container.animation_refs) entry.dependencies.push_back(clip.uuid);
                        for (const auto& [source, target] : container.material_remaps)
                            entry.dependencies.push_back(target);
                    } else entry.state = ArtifactLifecycleState::ImportFailed;
                } else {
                    ModelAsset asset;
                    if (ModelArtifactReader::read(
                            item.path(), asset, &read_error)) {
                        for (const auto& ref : asset.mesh_refs)
                            entry.dependencies.push_back(ref.uuid);
                        for (const auto& ref : asset.material_refs)
                            entry.dependencies.push_back(ref.uuid);
                        for (const auto& [source, target] : asset.material_remaps)
                            entry.dependencies.push_back(target);
                    }
                }
            } else if (entry.type == AssetType::Mesh) {
                MeshAsset asset;
                if (ModelArtifactReader::read(item.path(), asset, &read_error))
                    for (const auto& submesh : asset.submeshes)
                        if (submesh.material_ref.valid())
                            entry.dependencies.push_back(
                                submesh.material_ref.uuid);
            } else if (entry.type == AssetType::Environment) {
                EnvironmentAsset asset;
                if (ModelArtifactReader::read(item.path(), asset, &read_error)) {
                    entry.source_uuid=asset.source_uuid;entry.source_path=asset_root/asset.source_path;entry.state=ArtifactLifecycleState::Valid;
                    for(const auto& ref:asset.dependencies())entry.dependencies.push_back(ref.uuid);
                }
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
    for(auto& [uuid,entry]:entries_)if(entry.type==AssetType::Environment && discovered.contains(uuid) && entry.dependencies.size()==4) {
        for(size_t i=0;i<4;++i)if(auto child=entries_.find(entry.dependencies[i]);child!=entries_.end() && discovered.contains(child->first)) {
            child->second.source_uuid=i==3?child->first:entry.source_uuid;
            child->second.source_path=i==3?std::filesystem::path{}:entry.source_path;
            child->second.state=ArtifactLifecycleState::Valid;
        }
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

} // namespace sentwin::assets
