#include "ModelSourceMeta.h"
#include "../model/SkeletonAsset.h"
#include "ModelPrefabIdentity.h"
#include "../model/AnimationAsset.h"
#include "ModelFileFingerprint.h"
#include "../RegistryDiagnostics.h"
#include "../../core/Utf8Path.h"

#include "../AssetUuid.h"
#include "../artifact/ArtifactHeader.h"
#include "../artifact/ModelContainerArtifact.h"
#include "../artifact/ModelArtifact.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <nlohmann/json.hpp>
#include <sstream>
#include <stdexcept>
#include <set>
#include <unordered_map>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

using namespace sentwin::assets;

void fail(std::string* error, const std::string& message) {
    if (error) *error = message;
}

std::string hash_bytes(const void* data, size_t size) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    uint64_t hash = 14695981039346656037ull;
    for (size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 1099511628211ull;
    }
    std::ostringstream stream;
    stream << std::hex << std::setfill('0') << std::setw(16) << hash;
    return stream.str();
}

std::string file_hash_impl(const std::filesystem::path& path, std::string* error) {
    auto hash = read_model_file_fingerprint(path);
    if (hash.empty()) fail(error, "Cannot read model source content hash");
    return hash;
}

#define MODEL_SETTING_FIELDS(X) \
    X(preserve_node_hierarchy) X(triangulate) X(join_identical_vertices) \
    X(generate_missing_normals) X(generate_missing_tangents) X(import_vertex_colors) \
    X(use_vertex_colors) X(import_materials) X(import_textures) \
    X(import_embedded_textures) X(import_external_textures) X(import_skeleton) X(import_animations) \
    X(calculate_bounds) X(improve_vertex_cache_locality) X(optimize_overdraw) X(optimize_vertex_fetch) \
    X(generate_mesh_chunks) X(max_triangles_per_chunk) X(generate_lods) X(lod_count) \
    X(lod_reduction_ratio) X(lod_target_error) X(validate_data_structure) X(split_large_meshes) \
    X(max_vertices_per_mesh) X(max_indices_per_mesh) X(max_bone_influences) X(source_unit_scale) \
    X(material_remaps) X(texture_relocations)

nlohmann::json settings_json(const MeshImportSettings& settings) {
    nlohmann::json value;
#define WRITE_SETTING(field) value[#field] = settings.field;
    MODEL_SETTING_FIELDS(WRITE_SETTING)
#undef WRITE_SETTING
    if (settings.enable_skinning) value["enable_skinning"] = true;
    if (settings.enable_model_animation) value["enable_model_animation"] = true;
    const auto& c = settings.target_coordinate_system;
    value["coordinates"] = {static_cast<uint8_t>(c.handedness), static_cast<uint8_t>(c.up_axis),
        static_cast<uint8_t>(c.forward_axis), static_cast<uint8_t>(c.front_face), c.meters_per_unit};
    return value;
}

MeshImportSettings read_settings(const nlohmann::json& value) {
    MeshImportSettings settings;
#define READ_SETTING(field) settings.field = value.value(#field, settings.field);
    MODEL_SETTING_FIELDS(READ_SETTING)
#undef READ_SETTING
    settings.enable_skinning = value.value("enable_skinning", false);
    settings.enable_model_animation = value.value("enable_model_animation", false);
    if (value.contains("coordinates")) {
        auto& c = settings.target_coordinate_system;
        const auto& a = value.at("coordinates");
        c.handedness = static_cast<decltype(c.handedness)>(a.at(0).get<uint8_t>());
        c.up_axis = static_cast<decltype(c.up_axis)>(a.at(1).get<uint8_t>());
        c.forward_axis = static_cast<decltype(c.forward_axis)>(a.at(2).get<uint8_t>());
        c.front_face = static_cast<decltype(c.front_face)>(a.at(3).get<uint8_t>());
        c.meters_per_unit = a.at(4).get<float>();
    }
    std::string error;
    if (!settings.validate(&error)) throw std::runtime_error(error);
    return settings;
}
#undef MODEL_SETTING_FIELDS

std::string settings_hash_impl(const MeshImportSettings& settings) {
    const std::string serialized = settings_json(settings).dump();
    return hash_bytes(serialized.data(), serialized.size());
}

const char* dependency_kind_name(ModelDependencyKind kind) {
    switch (kind) {
    case ModelDependencyKind::Geometry: return "Geometry";
    case ModelDependencyKind::Material: return "Material";
    case ModelDependencyKind::Texture: return "Texture";
    }
    return "Texture";
}

ModelDependencyKind dependency_kind_from_name(const std::string& name) {
    if (name == "Geometry") return ModelDependencyKind::Geometry;
    if (name == "Material") return ModelDependencyKind::Material;
    return ModelDependencyKind::Texture;
}

void add_dependency(
    const std::filesystem::path& source_path,
    const std::filesystem::path& dependency_path,
    ModelDependencyKind kind,
    std::vector<ModelDependencyHash>& dependencies) {
    std::error_code error;
    const std::filesystem::path normalized =
        std::filesystem::absolute(
            dependency_path, error).lexically_normal();
    if (error) return;
    const bool present = std::filesystem::is_regular_file(normalized, error);
    const std::filesystem::path source_directory =
        std::filesystem::absolute(
            source_path.parent_path(), error).lexically_normal();
    std::filesystem::path stored_path =
        normalized.lexically_relative(source_directory);
    if (stored_path.empty()) stored_path = normalized;
    const auto found = std::find_if(
        dependencies.begin(), dependencies.end(),
        [&](const ModelDependencyHash& dependency) {
            return dependency.path == stored_path;
        });
    if (found != dependencies.end()) return;
    std::string hash_error;
    const std::string hash = present ? file_hash_impl(normalized, &hash_error) : std::string{};
    dependencies.push_back({stored_path, hash, kind});
}

void collect_gltf_dependencies(
    const std::filesystem::path& source_path,
    std::vector<ModelDependencyHash>& dependencies) {
    std::string extension = source_path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
    if (extension != ".gltf") return;
    try {
        std::ifstream input(source_path);
        nlohmann::json document;
        input >> document;
        const auto collect = [&](const char* collection,
                                 ModelDependencyKind kind) {
            if (!document.contains(collection) ||
                !document[collection].is_array()) return;
            for (const auto& value : document[collection]) {
                if (!value.contains("uri") ||
                    !value["uri"].is_string()) continue;
                const std::string uri = value["uri"].get<std::string>();
                if (uri.starts_with("data:")) continue;
                add_dependency(
                    source_path,
                    source_path.parent_path() /
                        std::filesystem::u8path(uri),
                    kind,
                    dependencies);
            }
        };
        collect("buffers", ModelDependencyKind::Geometry);
        collect("images", ModelDependencyKind::Texture);
    } catch (...) {
        // The importer reports malformed glTF; dependency discovery is best effort.
    }
}

void collect_obj_dependencies(
    const std::filesystem::path& source_path,
    std::vector<ModelDependencyHash>& dependencies) {
    std::string extension = source_path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
    if (extension != ".obj") return;
    std::ifstream input(source_path);
    std::string line;
    while (std::getline(input, line)) {
        std::istringstream stream(line);
        std::string keyword;
        stream >> keyword;
        if (keyword != "mtllib") continue;
        std::string filename;
        while (stream >> filename) {
            add_dependency(
                source_path,
                source_path.parent_path() /
                    std::filesystem::u8path(filename),
                ModelDependencyKind::Material,
                dependencies);
        }
    }
}

void collect_import_dependencies(
    const std::filesystem::path& source_path,
    const ModelImportResult& result,
    std::vector<ModelDependencyHash>& dependencies) {
    dependencies.clear();
    collect_gltf_dependencies(source_path, dependencies);
    collect_obj_dependencies(source_path, dependencies);
    for (const auto& path : result.material_override_sources)
        add_dependency(source_path, path, ModelDependencyKind::Material, dependencies);
    for (const auto& texture : result.texture_sources)
        if (!texture.embedded && !texture.resolved_path.empty())
            add_dependency(source_path, texture.resolved_path, ModelDependencyKind::Texture, dependencies);
    for (const auto& texture : result.textures) {
        if (!texture || texture->source_path.empty()) continue;
        if (sentwin::core::path_to_utf8(texture->source_path).starts_with("*")) continue;
        std::filesystem::path path = texture->source_path;
        if (path.is_relative() &&
            !std::filesystem::exists(path)) {
            path = source_path.parent_path() / path;
        }
        add_dependency(
            source_path, path, ModelDependencyKind::Texture,
            dependencies);
    }
    for (const auto& input : result.input.dependencies)
        add_dependency(source_path, input.path.is_absolute() ? input.path : source_path.parent_path() / input.path,
            input.kind, dependencies);
}

bool artifact_identity_matches(
    const std::filesystem::path& path,
    const std::string& uuid,
    AssetType type,
    uint32_t format_version,
    ModelContainerIndex* model_index = nullptr) {
    // An explicit reimport check is an integrity boundary. Do not trust a
    // cached file snapshot solely because size/mtime stayed the same.
    invalidate_artifact_file_cache(path);
    ArtifactIdentity identity;
    if (!(read_artifact_identity(path, identity, nullptr) &&
        identity.uuid == uuid &&
        identity.header.asset_type == type &&
        identity.header.format_version == format_version)) return false;
    if (type == AssetType::Model && format_version == kModelContainerArtifactFormatVersion) {
        ModelContainerPackage package;
        if (!ModelContainerIndexReader::read(path, package, nullptr, nullptr)) return false;
        if (model_index) *model_index = std::move(package.index);
        return true;
    }
    return ModelArtifactVerifier::verify(path, type, nullptr);
}

void ensure_ids(std::vector<std::string>& ids, size_t count) {
    ids.resize(count);
    for (std::string& id : ids) {
        if (id.empty()) id = generate_asset_uuid();
    }
}

} // namespace

namespace sentwin::assets {

ModelPrefabSummary ModelSourceMeta::prefab_summary() const {
    ModelPrefabSummary summary;
    summary.diagnostic = model_prefab_diagnostic;
    if (!summary.diagnostic.empty() || model_prefab_uuid.empty()) return summary;
    summary.uuid = model_prefab_uuid;
    const auto count = [&](const char* kind) {
        const auto found = prefab_identities.find(kind);
        return found == prefab_identities.end() ? size_t{0} : found->second.size();
    };
    summary.counts = {count("nodes"), count("meshes"), count("materials"), count("slots")};
    return summary;
}

bool ModelSourceMeta::validate(std::string* error) const {
    if ((version < 1 || version > kModelSourceMetaVersion) ||
        source_uuid.empty() ||
        importer != "AssimpMeshImporter" || importer_version == 0 ||
        source_hash.empty() || settings_hash.empty() ||
        model_artifact_uuid.empty()) {
        fail(error, "Model .meta contains an invalid identity or version");
        return false;
    }
    const auto valid_id = [](const std::string& id) {
        return !id.empty() && id.size() <= 256 && id != "." && id != ".." &&
            std::ranges::none_of(id, [](unsigned char ch) {
                return std::iscntrl(ch) || std::isspace(ch) || ch == '/' || ch == '\\';
            });
    };
    std::set<std::string> asset_ids;
    const auto add_asset = [&](const std::string& id) {
        return valid_id(id) && asset_ids.insert(id).second;
    };
    if (!add_asset(source_uuid) || !add_asset(model_artifact_uuid) ||
        (!skeleton_artifact_uuid.empty() && (!add_asset(skeleton_artifact_uuid) || model_prefab_uuid.empty())) ||
        (!model_prefab_uuid.empty() && !add_asset(model_prefab_uuid))) {
        fail(error, "Model .meta contains an invalid or duplicate asset UUID");
        return false;
    }
    for (const auto* ids : {&mesh_artifact_uuids, &material_artifact_uuids, &texture_artifact_uuids})
        for (const auto& id : *ids)
            if (!add_asset(id)) {
                fail(error, "Model .meta contains an invalid or duplicate subresource UUID");
                return false;
            }
    for (const auto& [uuid, path] : artifact_paths) {
        if (!valid_id(uuid) || path.empty() || path.has_root_path() ||
            std::ranges::any_of(path, [](const auto& part) { return part == ".."; })) {
            fail(error, "Model .meta contains an invalid Artifact path");
            return false;
        }
    }
    if (!model_prefab_uuid.empty()) {
        std::set<std::string> identities{source_uuid, model_artifact_uuid};
        const auto add = [&](const std::string& id) {
            return valid_id(id) && identities.insert(id).second;
        };
        if (identities.size() != 2 || !add(model_prefab_uuid)) {
            fail(error, "Model Prefab UUID collides with its source or Artifact");
            return false;
        }
        for (const auto& [kind, records] : prefab_identities)
            for (const auto& record : records)
                if (!add(record.id)) {
                    fail(error, "Model .meta contains a duplicate " + kind + " identity");
                    return false;
                }
        for (const auto& texture : texture_artifact_uuids)
            if (!add(texture)) {
                fail(error, "Model .meta contains a duplicate texture identity");
                return false;
            }
        if (model_prefab_diagnostic.empty()) {
            for (const auto& [kind, ids] : {
                    std::pair{"meshes", &mesh_artifact_uuids},
                    std::pair{"materials", &material_artifact_uuids}}) {
                const auto records = prefab_identities.find(kind);
                if (records == prefab_identities.end() ||
                    !std::ranges::equal(records->second, *ids, {}, &ModelIdentityEvidence::id)) {
                    fail(error, "Model .meta identity evidence does not match the " + std::string(kind) + " table");
                    return false;
                }
            }
            if (!prefab_identities.contains("nodes") || prefab_identities.at("nodes").empty() ||
                !prefab_identities.contains("slots")) {
                fail(error, "Model .meta is missing its Prefab node or slot identity table");
                return false;
            }
        }
    }
    return true;
}

std::filesystem::path model_owned_artifact_path(
    const ModelSourceMeta& meta, const std::string& uuid,
    const char* directory, const char* extension) {
    if (const auto found = meta.artifact_paths.find(uuid); found != meta.artifact_paths.end())
        return found->second;
    return std::filesystem::path(directory) / (uuid + extension);
}

std::filesystem::path model_meta_path(
    const std::filesystem::path& source_path) {
    std::filesystem::path result = source_path;
    result += L".meta";
    return result;
}

bool load_model_source_meta(
    const std::filesystem::path& path,
    ModelSourceMeta& meta,
    std::string* error) {
    try {
        diagnostics::count(diagnostics::Work::SourceMetaReads);
        diagnostics::count(diagnostics::Work::FileOpenAttempts);
        std::ifstream file(path);
        if (!file) {
            fail(error, "Cannot open Model .meta file");
            return false;
        }
        nlohmann::json root;
        file >> root;
        meta = {};
        meta.version = root.value("version", 0u);
        meta.source_uuid = root.value("source_uuid", "");
        meta.source_path = sentwin::core::path_from_utf8(
            root.value("source_path", ""));
        meta.importer = root.value("importer", "");
        meta.importer_version = root.value("importer_version", 0u);
        meta.source_hash = root.value("source_hash", "");
        meta.settings_hash = root.value("settings_hash", "");
        meta.target_platform = root.value("target_platform", "");
        meta.import_settings.reset();
        if (root.contains("import_settings")) meta.import_settings = read_settings(root.at("import_settings"));
        meta.texture_sources.clear();
        for (const auto& t : root.value("texture_sources", nlohmann::json::array()))
            meta.texture_sources.push_back({t.at("reference"),
                sentwin::core::path_from_utf8(t.value("resolved_path", "")),
                t.value("embedded", false), t.value("missing", false), t.value("enabled", true)});
        meta.model_artifact_version =
            root.value("model_artifact_version", 1u);
        meta.mesh_artifact_version =
            root.value("mesh_artifact_version", 1u);
        meta.material_artifact_version =
            root.value("material_artifact_version", 1u);
        meta.texture_artifact_version =
            root.value("texture_artifact_version", 1u);
        meta.dependencies.clear();
        if (root.contains("dependencies") &&
            root["dependencies"].is_array()) {
            for (const auto& value : root["dependencies"]) {
                meta.dependencies.push_back({
                    sentwin::core::path_from_utf8(
                        value.value("path", "")),
                    value.value("hash", ""),
                    dependency_kind_from_name(
                        value.value("kind", "Texture"))
                });
            }
        }
        meta.model_artifact_uuid = root.value("model_artifact_uuid", "");
        meta.skeleton_artifact_uuid = root.value("skeleton_artifact_uuid", "");
        meta.mesh_artifact_uuids =
            root.value("mesh_artifact_uuids", std::vector<std::string>{});
        meta.material_artifact_uuids =
            root.value("material_artifact_uuids", std::vector<std::string>{});
        meta.texture_artifact_uuids =
            root.value("texture_artifact_uuids", std::vector<std::string>{});
        meta.texture_identity_map = root.value("texture_identity_map", std::map<std::string, std::string>{});
        meta.generation = root.value("generation", "");
        meta.model_prefab_uuid = root.value("model_prefab_uuid", "");
        meta.model_prefab_diagnostic = root.value("model_prefab_diagnostic", "");
        const auto identities = root.value("prefab_identities", nlohmann::json::object());
        for (const auto& [kind, records] : identities.items()) {
            auto& target = meta.prefab_identities[kind];
            for (const auto& record : records)
                target.push_back({record.at("id"), record.at("source_key"),
                    record.at("content"), record.at("context"), record.value("anchor", "")});
        }
        const auto paths = root.value("artifact_paths", nlohmann::json::object());
        for (const auto& [uuid, value] : paths.items())
            meta.artifact_paths.emplace(uuid, sentwin::core::path_from_utf8(value.get<std::string>()));
        return meta.validate(error);
    } catch (const std::exception& exception) {
        fail(error, std::string("Invalid Model .meta: ") + exception.what());
        return false;
    }
}

bool replace_model_import_file(const std::filesystem::path& staged,
    const std::filesystem::path& destination, std::string* error) {
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(destination, ec);
    if (std::filesystem::exists(status) &&
        (!std::filesystem::is_regular_file(status) ||
        (status.permissions() & (std::filesystem::perms::owner_write |
            std::filesystem::perms::group_write | std::filesystem::perms::others_write)) ==
            std::filesystem::perms::none)) {
        fail(error, "Import destination is read-only or not a regular file");
        return false;
    }
#ifdef _WIN32
    if (MoveFileExW(staged.c_str(), destination.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    ec = std::error_code(static_cast<int>(GetLastError()), std::system_category());
#else
    std::filesystem::rename(staged, destination, ec);
    if (!ec) return true;
#endif
    fail(error, "Cannot replace Model import file: " + ec.message());
    return false;
}

bool save_model_source_meta(
    const ModelSourceMeta& meta,
    const std::filesystem::path& path,
    std::string* error) {
    if (!meta.validate(error)) return false;
    std::filesystem::path temporary;
    try {
        nlohmann::json dependencies = nlohmann::json::array();
        for (const ModelDependencyHash& dependency : meta.dependencies) {
            dependencies.push_back({
                {"path", sentwin::core::path_to_utf8(dependency.path)},
                {"hash", dependency.hash},
                {"kind", dependency_kind_name(dependency.kind)}
            });
        }
        nlohmann::json root{
            {"version", meta.version},
            {"source_uuid", meta.source_uuid},
            {"source_path", sentwin::core::path_to_utf8(meta.source_path)},
            {"importer", meta.importer},
            {"importer_version", meta.importer_version},
            {"source_hash", meta.source_hash},
            {"settings_hash", meta.settings_hash},
            {"target_platform", meta.target_platform},
            {"model_artifact_version", meta.model_artifact_version},
            {"mesh_artifact_version", meta.mesh_artifact_version},
            {"material_artifact_version", meta.material_artifact_version},
            {"texture_artifact_version", meta.texture_artifact_version},
            {"dependencies", std::move(dependencies)},
            {"model_artifact_uuid", meta.model_artifact_uuid},
            {"mesh_artifact_uuids", meta.mesh_artifact_uuids},
            {"material_artifact_uuids", meta.material_artifact_uuids},
            {"texture_artifact_uuids", meta.texture_artifact_uuids}
        };
        root["texture_identity_map"] = meta.texture_identity_map;
        root["generation"] = meta.generation;
        root["model_prefab_uuid"] = meta.model_prefab_uuid;
        if (!meta.skeleton_artifact_uuid.empty()) root["skeleton_artifact_uuid"] = meta.skeleton_artifact_uuid;
        root["model_prefab_diagnostic"] = meta.model_prefab_diagnostic;
        auto& identities = root["prefab_identities"] = nlohmann::json::object();
        for (const auto& [kind, records] : meta.prefab_identities) {
            auto& target = identities[kind] = nlohmann::json::array();
            for (const auto& record : records)
                target.push_back({{"id", record.id}, {"source_key", record.source_key},
                    {"content", record.content}, {"context", record.context}, {"anchor", record.anchor}});
        }
        auto& paths = root["artifact_paths"] = nlohmann::json::object();
        for (const auto& [uuid, value] : meta.artifact_paths)
            paths[uuid] = sentwin::core::path_to_utf8(value);
        if (meta.import_settings) root["import_settings"] = settings_json(*meta.import_settings);
        root["texture_sources"] = nlohmann::json::array();
        for (const auto& t : meta.texture_sources)
            root["texture_sources"].push_back({{"reference", t.reference},
                {"resolved_path", sentwin::core::path_to_utf8(t.resolved_path)},
                {"embedded", t.embedded}, {"missing", t.missing}, {"enabled", t.enabled}});
        temporary = path;
        temporary += ".tmp." + generate_asset_uuid();
        std::ofstream file(temporary, std::ios::trunc);
        file << root.dump(2);
        file.close();
        if (!file) throw std::runtime_error("write failed");
        std::string reason;
        if (replace_model_import_file(temporary, path, &reason)) return true;
        throw std::runtime_error(reason);
    } catch (const std::exception& exception) {
        std::error_code ignored;
        if (!temporary.empty()) std::filesystem::remove(temporary, ignored);
        fail(error, std::string("Cannot save Model .meta: ") + exception.what());
        return false;
    }
}

static bool prepare_model_animations(ModelImportResult& result, ModelSourceMeta& meta, std::string* error) {
    if (result.animations.empty()) {
        meta.prefab_identities.erase("animations");
        return true;
    }
    if (!result.skeleton || result.animations.size() > kModelClipLimit) {
        fail(error, "Animation Clips require a verified Skeleton and must fit the Clip budget");
        return false;
    }
    const auto& identities = meta.prefab_identities.at("nodes");
    std::vector<ModelIdentityEvidence> next;
    std::set<std::pair<std::string, std::string>> unique;
    std::size_t key_count = 0;
    for (auto& imported : result.animations) {
        if (!imported.clip || imported.clip->tracks.size() != imported.source_nodes.size() ||
            imported.clip->key_count() > kModelAnimationKeyLimit - key_count) {
            fail(error, "Invalid imported Clip track mapping or Model animation key budget");
            return false;
        }
        auto& clip = *imported.clip;
        key_count += clip.key_count();
        clip.model = result.skeleton->model;
        clip.prefab = result.skeleton->prefab;
        clip.skeleton = result.skeleton->handle;
        for (std::size_t i = 0; i < clip.tracks.size(); ++i)
            clip.tracks[i].bone = identities.at(imported.source_nodes.at(i)).id;
        std::ranges::sort(clip.tracks, {}, &AnimationTrack::bone);
        model_prefab_identity::EvidenceDigest binding, content;
        content.add(std::bit_cast<uint64_t>(clip.duration));
        for (const auto& track : clip.tracks) {
            binding.add(track.bone);
            const auto channels = [&](const auto& keys) {
                binding.add(uint32_t(!keys.empty()));
                content.add(uint32_t(keys.size()));
                for (const auto& key : keys) {
                    content.add(std::bit_cast<uint64_t>(key.seconds));
                    for (glm::length_t axis = 0; axis < key.value.length(); ++axis)
                        content.add(key.value[axis]);
                }
            };
            channels(track.translations);
            channels(track.rotations);
            channels(track.scales);
        }
        if (imported.persistent_id.empty() && !unique.emplace(binding.get(), content.get()).second) {
            fail(error, "Animation Clip identity is ambiguous: identical stable bindings and samples");
            return false;
        }
        next.push_back({{}, imported.persistent_id, content.get(), binding.get(), binding.get()});
    }
    auto& previous = meta.prefab_identities["animations"];
    if (!model_prefab_identity::match("animations", previous, next, false, error)) return false;
    for (std::size_t i = 0; i < result.animations.size(); ++i) {
        auto& clip = *result.animations[i].clip;
        const auto prior = std::ranges::find(previous, next[i].id, &ModelIdentityEvidence::id);
        if (prior != previous.end() && prior->context != next[i].context) {
            fail(error, "Published animation Clip lost or changed a joint or channel binding: " + clip.name);
            return false;
        }
        clip.handle.uuid = next[i].id;
        if (!clip.validate(error) || !clip.binds(*result.skeleton)) return false;
        result.model->animation_refs.push_back(clip.handle);
    }
    previous = std::move(next);
    return true;
}

bool prepare_model_source_meta(
    const std::filesystem::path& source_path,
    const MeshImportSettings& settings,
    ModelImportResult& result,
    ModelSourceMeta& meta,
    std::string* error, bool generate_template, bool verified_legacy_rig_table,
    bool preserve_legacy_asset_ids) {
    if (!result.success || !result.model) {
        fail(error, "Cannot prepare .meta for an unsuccessful model import");
        return false;
    }
    const std::filesystem::path meta_path = model_meta_path(source_path);
    std::error_code filesystem_error;
    const bool previously_imported = std::filesystem::exists(meta_path, filesystem_error);
    if (filesystem_error) {
        fail(error, filesystem_error.message());
        return false;
    }
    if (previously_imported) {
        if (!load_model_source_meta(meta_path, meta, error)) return false;
    } else {
        meta.source_uuid = generate_asset_uuid();
        meta.model_artifact_uuid = preserve_legacy_asset_ids
            ? result.model->handle.uuid : generate_asset_uuid();
        if (preserve_legacy_asset_ids) {
            for (const auto& mesh : result.meshes)
                meta.mesh_artifact_uuids.push_back(mesh->handle.uuid);
            for (const auto& material : result.materials)
                meta.material_artifact_uuids.push_back(material->handle.uuid);
            for (const auto& texture : result.textures)
                meta.texture_artifact_uuids.push_back(texture->handle.uuid);
        } else {
            ensure_ids(meta.texture_artifact_uuids, result.textures.size());
        }
    }
    const auto previous_source_hash = meta.source_hash;
    const auto previous_settings_hash = meta.settings_hash;
    const auto previous_dependencies = meta.dependencies;
    const auto previous_importer_version = meta.importer_version;
    meta.version = kModelSourceMetaVersion;
    meta.importer = "AssimpMeshImporter";
    meta.importer_version = kAssimpMeshImporterVersion;
    meta.model_artifact_version = kJsonArtifactFormatVersion;
    meta.mesh_artifact_version = kMeshArtifactFormatVersion;
    meta.material_artifact_version = kJsonArtifactFormatVersion;
    meta.texture_artifact_version = kTextureArtifactFormatVersion;
    meta.source_hash = file_hash_impl(source_path, error);
    if (meta.source_hash.empty()) return false;
    meta.settings_hash = settings_hash_impl(settings);
    meta.target_platform = model_import_target_platform();
    meta.import_settings = settings;
    meta.texture_sources = result.texture_sources;
    meta.source_path = source_path.lexically_normal();
    collect_import_dependencies(source_path, result, meta.dependencies);
    const auto structural = [](std::vector<ModelDependencyHash> dependencies) {
        std::erase_if(dependencies, [](const auto& dep) { return dep.kind == ModelDependencyKind::Texture; });
        std::ranges::sort(dependencies, {}, &ModelDependencyHash::path);
        return dependencies;
    };
    const bool same_source = previous_source_hash == meta.source_hash &&
        previous_importer_version == kAssimpMeshImporterVersion &&
        structural(previous_dependencies) == structural(meta.dependencies);
    auto alternate_animation_setting = settings;
    alternate_animation_setting.enable_model_animation = !settings.enable_model_animation;
    const bool same_input = same_source && (previous_settings_hash == meta.settings_hash ||
        previous_settings_hash == settings_hash_impl(alternate_animation_setting));
    const bool deforming = result.has_deformation || result.skeleton ||
        !result.animations.empty() || result.statistics.bone_count ||
        result.model->skeleton_ref.valid() || !result.model->animation_refs.empty() ||
        std::ranges::any_of(result.meshes, [](const auto& mesh) {
            return !mesh->geometry.vertices.bone_weights.empty();
        });
    const bool rig = settings.enable_skinning && !result.skins.empty();
    auto legacy_settings = settings;
    legacy_settings.enable_skinning = false;
    legacy_settings.enable_model_animation = false;
    const bool rig_migration = rig && verified_legacy_rig_table && same_source &&
        previous_settings_hash == settings_hash_impl(legacy_settings);
    if ((!meta.skeleton_artifact_uuid.empty() && !rig) || (rig && !generate_template)) {
        fail(error, "A published Skeleton requires a validated skin and complete Model container");
        return false;
    }
    if (generate_template && (!deforming || rig)) {
        meta.model_prefab_diagnostic.clear();
        for (const auto& node : result.model->nodes) {
            glm::vec3 position, scale;
            glm::quat rotation;
            if (!model_prefab_local_transform(node.local_transform, position, rotation, scale)) {
                fail(error, "Model Prefab cannot represent the local transform at " + node.source_node_path);
                return false;
            }
        }
        if (!model_prefab_identity::prepare(result, meta, same_input,
                !previously_imported || same_input || rig_migration, error)) return false;
    } else {
        if (generate_template) meta.model_prefab_diagnostic =
            "Model Prefab generation is unavailable for skinned, morph, skeletal or animated models.";
        ensure_ids(meta.mesh_artifact_uuids, result.meshes.size());
        ensure_ids(meta.material_artifact_uuids, result.materials.size());
    }
    const auto old_texture_ids = meta.texture_artifact_uuids;
    meta.texture_artifact_uuids.resize(result.textures.size());
    std::map<std::string, std::vector<std::string>> texture_bindings;
    for (size_t i = 0; i < result.materials.size(); ++i)
        for (const auto& binding : result.materials[i]->textures)
            texture_bindings[binding.texture_ref.uuid].push_back(meta.material_artifact_uuids[i] +
                ":" + std::to_string(static_cast<unsigned>(binding.semantic)));
    std::vector<std::string> texture_keys;
    std::set<std::string> seen_texture_keys;
    for (size_t i = 0; i < result.textures.size(); ++i) {
        const auto original = result.textures[i]->handle.uuid;
        const auto source_key = result.texture_source_keys.find(original);
        auto key = original; // Legacy/synthetic import callers.
        if (source_key != result.texture_source_keys.end()) {
            auto bindings = texture_bindings[original];
            bindings.push_back("source:" + source_key->second);
            // Embedded numeric references have no permanence across source edits.
            if (source_key->second.starts_with("*") || source_key->second.starts_with("opacity:*"))
                bindings.push_back("embedded:" + meta.source_hash);
            key = "binding:" + model_prefab_identity::combined(std::move(bindings));
        }
        if (!seen_texture_keys.insert(key).second) {
            fail(error, "Model texture identity conflict: duplicate source and material binding evidence");
            return false;
        }
        texture_keys.push_back(key);
        const auto found = meta.texture_identity_map.find(key);
        const auto legacy = meta.texture_identity_map.find(original);
        if (found != meta.texture_identity_map.end()) {
            meta.texture_artifact_uuids[i] = found->second;
        } else if (legacy != meta.texture_identity_map.end()) {
            meta.texture_artifact_uuids[i] = legacy->second;
        } else if (!previously_imported || ((same_input || rig_migration) && old_texture_ids.size() == result.textures.size() &&
                       std::ranges::none_of(meta.texture_identity_map, [](const auto& pair) {
                           return pair.first.starts_with("binding:");
                       }))) {
            meta.texture_artifact_uuids[i] = old_texture_ids[i];
        } else {
            meta.texture_artifact_uuids[i] = generate_asset_uuid();
        }
    }
    for (size_t i = 0; i < result.textures.size(); ++i)
        meta.texture_identity_map[texture_keys[i]] = meta.texture_artifact_uuids[i];

    std::unordered_map<std::string, AssetHandle> meshes;
    std::unordered_map<std::string, AssetHandle> materials;
    std::unordered_map<std::string, AssetHandle> textures;
    for (size_t i = 0; i < result.meshes.size(); ++i) {
        meshes[result.meshes[i]->handle.uuid] = {meta.mesh_artifact_uuids[i]};
        result.meshes[i]->handle.uuid = meta.mesh_artifact_uuids[i];
    }
    for (size_t i = 0; i < result.materials.size(); ++i) {
        materials[result.materials[i]->handle.uuid] =
            {meta.material_artifact_uuids[i]};
        result.materials[i]->handle.uuid = meta.material_artifact_uuids[i];
    }
    for (size_t i = 0; i < result.textures.size(); ++i) {
        textures[result.textures[i]->handle.uuid] =
            {meta.texture_artifact_uuids[i]};
        result.textures[i]->handle.uuid = meta.texture_artifact_uuids[i];
    }
    result.model->handle.uuid = meta.model_artifact_uuid;
    if (rig) {
        if (meta.skeleton_artifact_uuid.empty()) meta.skeleton_artifact_uuid = generate_asset_uuid();
        auto skeleton = std::make_shared<SkeletonAsset>();
        skeleton->handle.uuid = meta.skeleton_artifact_uuid;
        skeleton->name = result.model->name;
        skeleton->model = result.model->handle;
        skeleton->prefab.uuid = meta.model_prefab_uuid;
        const auto& identities = meta.prefab_identities.at("nodes");
        const auto& nodes = result.model->nodes;
        std::vector<glm::mat4> world(nodes.size());
        for (std::size_t i = 0; i < nodes.size(); ++i)
            world[i] = nodes[i].parent_index == kInvalidModelNodeIndex ? nodes[i].local_transform :
                world.at(nodes[i].parent_index) * nodes[i].local_transform;
        std::set<uint32_t> joints;
        for (const auto& binding : result.skins) joints.insert(binding.joint_nodes.begin(), binding.joint_nodes.end());
        for (const auto i : joints) {
            auto parent = nodes.at(i).parent_index;
            while (parent != kInvalidModelNodeIndex && !joints.contains(parent)) parent = nodes.at(parent).parent_index;
            skeleton->bones.push_back({identities.at(i).id,
                parent == kInvalidModelNodeIndex ? std::string{} : identities.at(parent).id, world.at(i)});
        }
        for (const auto& imported : result.skins) {
            if (imported.joint_nodes.size() != imported.inverse_binds.size() ||
                !valid_skin_weights(result.meshes.at(imported.mesh)->geometry.vertices, imported.joint_nodes.size())) {
                fail(error, "Invalid skinned mesh weight data"); return false;
            }
            auto& mesh = *result.meshes.at(imported.mesh);
            SkinMeshBinding binding{mesh.handle, identities.at(imported.owner).id, world.at(imported.owner)};
            std::vector<std::pair<std::string, std::size_t>> order;
            for (std::size_t j = 0; j < imported.joint_nodes.size(); ++j)
                order.emplace_back(identities.at(imported.joint_nodes[j]).id, j);
            std::ranges::sort(order);
            std::vector<uint32_t> remap(order.size());
            for (std::size_t j = 0; j < order.size(); ++j) {
                remap[order[j].second] = static_cast<uint32_t>(j);
                binding.joints.push_back({order[j].first, imported.inverse_binds[order[j].second]});
            }
            for (auto& indices : mesh.geometry.vertices.bone_indices)
                for (unsigned j = 0; j < 4; ++j) indices[j] = remap.at(indices[j]);
            mesh.skin_enabled = true;
            skeleton->meshes.push_back(std::move(binding));
        }
        if (!skeleton->validate(error)) return false;
        result.model->skeleton_ref = skeleton->handle;
        result.skeleton = std::move(skeleton);
    }
    if (rig && !prepare_model_animations(result, meta, error)) return false;
    result.model->use_imported_materials = settings.import_materials;
    result.model->material_remaps = settings.material_remaps;
    for (AssetHandle& ref : result.model->mesh_refs) if (meshes.contains(ref.uuid)) ref = meshes.at(ref.uuid);
    for (AssetHandle& ref : result.model->material_refs) if (materials.contains(ref.uuid)) ref = materials.at(ref.uuid);
    for (ModelNode& node : result.model->nodes)
        for (AssetHandle& ref : node.mesh_refs) if (meshes.contains(ref.uuid)) ref = meshes.at(ref.uuid);
    for (auto& mesh : result.meshes) {
        for (SubMesh& submesh : mesh->submeshes)
            if (materials.contains(submesh.material_ref.uuid))
                submesh.material_ref = materials.at(submesh.material_ref.uuid);
        for (MeshChunk& chunk : mesh->chunks)
            if (materials.contains(chunk.material_ref.uuid))
                chunk.material_ref = materials.at(chunk.material_ref.uuid);
    }
    for (auto& material : result.materials)
        for (MaterialTextureBinding& binding : material->textures)
            if (textures.contains(binding.texture_ref.uuid))
                binding.texture_ref = textures.at(binding.texture_ref.uuid);
    return meta.validate(error) && result.validate(error);
}

std::string calculate_model_file_hash(
    const std::filesystem::path& path,
    std::string* error) {
    return file_hash_impl(path, error);
}

std::string calculate_model_settings_hash(
    const MeshImportSettings& settings) {
    return settings_hash_impl(settings);
}

ModelImportInput snapshot_model_import_input(
    const std::filesystem::path& path, const MeshImportSettings& settings,
    const std::vector<std::filesystem::path>& material_overrides) {
    ModelImportInput input;
    input.source_hash = read_model_file_fingerprint(path);
    input.meta_hash = read_model_file_fingerprint(model_meta_path(path));
    input.settings_hash = settings_hash_impl(settings);
    collect_gltf_dependencies(path, input.dependencies);
    collect_obj_dependencies(path, input.dependencies);
    for (const auto& override_path : material_overrides)
        add_dependency(path, override_path, ModelDependencyKind::Material, input.dependencies);
    return input;
}

bool validate_model_import_input(
    const std::filesystem::path& path, const MeshImportSettings& settings,
    const ModelImportInput& input, std::string* error) {
    if (input.source_hash.empty() || input.source_hash != read_model_file_fingerprint(path) ||
        input.meta_hash != read_model_file_fingerprint(model_meta_path(path)) ||
        (!input.settings_hash.empty() && input.settings_hash != settings_hash_impl(settings))) {
        fail(error, "Model source, metadata or import settings changed during import");
        return false;
    }
    for (const auto& dep : input.dependencies) {
        const auto absolute = dep.path.is_absolute() ? dep.path : path.parent_path() / dep.path;
        if (dep.hash != read_model_file_fingerprint(absolute) ||
            (dep.hash.empty() && dep.kind == ModelDependencyKind::Geometry)) {
            fail(error, "Model dependency changed or required geometry is missing: " +
                sentwin::core::path_to_utf8(absolute));
            return false;
        }
    }
    return true;
}

std::string model_import_target_platform() {
#if defined(_WIN32)
    const std::string os = "windows";
#elif defined(__APPLE__)
    const std::string os = "macos";
#else
    const std::string os = "linux";
#endif
#if defined(_M_ARM64) || defined(__aarch64__)
    return os + "-arm64-raw-v1";
#elif defined(_M_X64) || defined(__x86_64__)
    return os + "-x64-raw-v1";
#else
    return os + "-other-" + std::to_string(sizeof(void*) * 8) + "-raw-v1";
#endif
}

bool evaluate_model_reimport(
    const std::filesystem::path& source_path,
    const MeshImportSettings& settings,
    const std::filesystem::path& artifact_root,
    ModelReimportCheck& check,
    std::string* error) {
    check = {};
    ModelSourceMeta meta;
    if (!load_model_source_meta(
            model_meta_path(source_path), meta, nullptr)) {
        check.reason = "Model .meta is missing or requires migration";
        return true;
    }
    if (meta.version != kModelSourceMetaVersion ||
        meta.target_platform != model_import_target_platform() ||
        meta.importer != "AssimpMeshImporter" ||
        meta.importer_version != kAssimpMeshImporterVersion ||
        (meta.model_artifact_version != kJsonArtifactFormatVersion &&
         meta.model_artifact_version !=
            kModelContainerArtifactFormatVersion) ||
        (meta.mesh_artifact_version != kMeshArtifactFormatVersion &&
         meta.mesh_artifact_version !=
            kModelContainerArtifactFormatVersion) ||
        meta.material_artifact_version != kJsonArtifactFormatVersion ||
        meta.texture_artifact_version != kTextureArtifactFormatVersion) {
        check.reason = "Importer, target platform or Artifact schema version changed";
        return true;
    }
    if (meta.source_path.lexically_normal() != source_path.lexically_normal()) {
        check.reason = "Model moved with its metadata";
        return true;
    }

    const std::string source_hash =
        file_hash_impl(source_path, error);
    if (source_hash.empty()) return false;
    if (source_hash != meta.source_hash) {
        check.reason = "Source file content changed";
        return true;
    }
    if (settings_hash_impl(settings) != meta.settings_hash) {
        check.reason = "Import Settings changed";
        return true;
    }

    const auto artifact_exists = [&](const std::string& uuid,
                                     const char* directory,
                                     const char* extension,
                                     AssetType type,
                                     uint32_t version,
                                     ModelContainerIndex* index = nullptr) {
        return !uuid.empty() && artifact_identity_matches(
            artifact_root / model_owned_artifact_path(meta, uuid, directory, extension),
            uuid, type, version, index);
    };
    ModelContainerIndex index;
    if (!artifact_exists(
            meta.model_artifact_uuid, "models", ".model",
            AssetType::Model, meta.model_artifact_version, &index)) {
        check.reason = "Model Artifact is missing or stale";
        return true;
    }
    if (meta.model_artifact_version == kModelContainerArtifactFormatVersion) {
        if (index.skeleton_ref.uuid != meta.skeleton_artifact_uuid ||
            (!meta.skeleton_artifact_uuid.empty() && !artifact_exists(meta.skeleton_artifact_uuid,
                "skeletons", ".skeleton", AssetType::Skeleton, kBinaryArtifactFormatVersion))) {
            check.reason = "Skeleton Artifact is missing or stale";
            return true;
        }
        std::vector<std::string> animation_ids;
        if (const auto clips = meta.prefab_identities.find("animations"); clips != meta.prefab_identities.end())
            for (const auto& clip : clips->second) animation_ids.push_back(clip.id);
        if (!std::ranges::equal(index.animation_refs, animation_ids, {}, &AssetHandle::uuid) ||
            std::ranges::any_of(animation_ids, [&](const auto& id) {
                return !artifact_exists(id, "animations", ".animation", AssetType::Animation, kBinaryArtifactFormatVersion);
            })) {
            check.reason = "Animation Clip Artifact is missing or stale";
            return true;
        }
        if ((meta.model_prefab_uuid.empty() && meta.model_prefab_diagnostic.empty()) ||
            index.prefab.diagnostic != meta.model_prefab_diagnostic ||
            (index.prefab.diagnostic.empty() && index.prefab.uuid != meta.model_prefab_uuid)) {
            check.reason = "Model Prefab metadata is missing or stale";
            return true;
        }
    } else {
        check.reason = "Legacy Model Artifact needs its first generated template";
        return true;
    }
    if (meta.model_artifact_version !=
        kModelContainerArtifactFormatVersion)
      for (const std::string& uuid : meta.mesh_artifact_uuids) {
          if (!artifact_exists(
                  uuid, "meshes", ".mesh", AssetType::Mesh,
                  meta.mesh_artifact_version)) {
              check.reason = "Mesh Artifact is missing or stale";
              return true;
          }
      }
    for (const std::string& uuid : meta.material_artifact_uuids) {
        if (!artifact_exists(
                uuid, "materials", ".material",
                AssetType::Material, meta.material_artifact_version)) {
            check.reason = "Material Artifact is missing or stale";
            return true;
        }
    }
    for (const std::string& uuid : meta.texture_artifact_uuids) {
        if (!artifact_exists(
                uuid, "textures", ".texture", AssetType::Texture,
                meta.texture_artifact_version)) {
            check.reason = "Texture Artifact is missing or stale";
            return true;
        }
    }

    bool dependency_changed = false;
    bool geometry_dependency_changed = false;
    for (const ModelDependencyHash& dependency : meta.dependencies) {
        std::filesystem::path path = dependency.path;
        if (path.is_relative()) path = source_path.parent_path() / path;
        const std::string current_hash = file_hash_impl(path, nullptr);
        if (current_hash != dependency.hash) {
            dependency_changed = true;
            // A material library may change material membership and therefore
            // Assimp mesh partitioning/references, not only scalar parameters.
            // Only pixel-content dependencies are proven geometry-independent.
            geometry_dependency_changed |=
                dependency.kind != ModelDependencyKind::Texture;
        }
    }
    if (!dependency_changed) {
        check.decision = ModelReimportDecision::Unchanged;
        check.reason = "Source, settings, dependencies, and Artifacts are unchanged";
    } else if (!geometry_dependency_changed && meta.skeleton_artifact_uuid.empty()) {
        check.decision = ModelReimportDecision::DependenciesOnly;
        check.reason = "Only Texture content dependencies changed";
    } else {
        check.reason = "Geometry or Material-library dependency changed";
    }
    return true;
}

} // namespace sentwin::assets
