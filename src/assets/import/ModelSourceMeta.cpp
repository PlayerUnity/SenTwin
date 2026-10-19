#include "ModelSourceMeta.h"
#include "../../core/Utf8Path.h"

#include "../AssetUuid.h"
#include "../artifact/ArtifactHeader.h"
#include "../artifact/ModelContainerArtifact.h"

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

namespace {

using namespace nexus::assets;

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
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        fail(error, "Cannot open model source while calculating its hash");
        return {};
    }
    uint64_t hash = 14695981039346656037ull;
    std::array<char, 64 * 1024> buffer{};
    while (file) {
        file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        for (std::streamsize i = 0; i < file.gcount(); ++i) {
            hash ^= static_cast<uint8_t>(buffer[static_cast<size_t>(i)]);
            hash *= 1099511628211ull;
        }
    }
    std::ostringstream stream;
    stream << std::hex << std::setfill('0') << std::setw(16) << hash;
    return stream.str();
}

std::string settings_hash_impl(const MeshImportSettings& settings) {
    const nlohmann::json value{
        settings.preserve_node_hierarchy, settings.triangulate,
        settings.join_identical_vertices, settings.generate_missing_normals,
        settings.generate_missing_tangents, settings.import_vertex_colors,
        settings.use_vertex_colors,
        settings.import_materials, settings.import_textures,
        settings.import_skeleton, settings.import_animations,
        settings.calculate_bounds, settings.improve_vertex_cache_locality,
        settings.optimize_overdraw, settings.optimize_vertex_fetch,
        settings.generate_mesh_chunks, settings.max_triangles_per_chunk,
        settings.generate_lods, settings.lod_count,
        settings.lod_reduction_ratio, settings.lod_target_error,
        settings.validate_data_structure, settings.split_large_meshes,
        settings.max_vertices_per_mesh, settings.max_indices_per_mesh,
        settings.max_bone_influences, settings.source_unit_scale,
        static_cast<uint8_t>(settings.target_coordinate_system.handedness),
        static_cast<uint8_t>(settings.target_coordinate_system.up_axis),
        static_cast<uint8_t>(settings.target_coordinate_system.forward_axis),
        static_cast<uint8_t>(settings.target_coordinate_system.front_face),
        settings.target_coordinate_system.meters_per_unit
    };
    const std::string serialized = value.dump();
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
    if (error ||
        !std::filesystem::is_regular_file(normalized, error))
        return;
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
    const std::string hash = file_hash_impl(normalized, &hash_error);
    if (hash.empty()) return;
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
    for (const auto& texture : result.textures) {
        if (!texture || texture->source_path.empty()) continue;
        std::filesystem::path path = texture->source_path;
        if (path.is_relative() &&
            !std::filesystem::exists(path)) {
            path = source_path.parent_path() / path;
        }
        add_dependency(
            source_path, path, ModelDependencyKind::Texture,
            dependencies);
    }
}

bool artifact_identity_matches(
    const std::filesystem::path& path,
    AssetType type,
    uint32_t format_version) {
    ArtifactIdentity identity;
    return read_artifact_identity(path, identity, nullptr) &&
        identity.header.asset_type == type &&
        identity.header.format_version == format_version;
}

void ensure_ids(std::vector<std::string>& ids, size_t count) {
    ids.resize(count);
    for (std::string& id : ids) {
        if (id.empty()) id = generate_asset_uuid();
    }
}

} // namespace

namespace nexus::assets {

bool ModelSourceMeta::validate(std::string* error) const {
    if ((version != 1 && version != kModelSourceMetaVersion) ||
        source_uuid.empty() ||
        importer != "AssimpMeshImporter" || importer_version == 0 ||
        source_hash.empty() || settings_hash.empty() ||
        model_artifact_uuid.empty()) {
        fail(error, "Model .meta contains an invalid identity or version");
        return false;
    }
    return true;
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
        std::ifstream file(path);
        if (!file) {
            fail(error, "Cannot open Model .meta file");
            return false;
        }
        nlohmann::json root;
        file >> root;
        meta.version = root.value("version", 0u);
        meta.source_uuid = root.value("source_uuid", "");
        meta.source_path = nexus::core::path_from_utf8(
            root.value("source_path", ""));
        meta.importer = root.value("importer", "");
        meta.importer_version = root.value("importer_version", 0u);
        meta.source_hash = root.value("source_hash", "");
        meta.settings_hash = root.value("settings_hash", "");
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
                    nexus::core::path_from_utf8(
                        value.value("path", "")),
                    value.value("hash", ""),
                    dependency_kind_from_name(
                        value.value("kind", "Texture"))
                });
            }
        }
        meta.model_artifact_uuid = root.value("model_artifact_uuid", "");
        meta.mesh_artifact_uuids =
            root.value("mesh_artifact_uuids", std::vector<std::string>{});
        meta.material_artifact_uuids =
            root.value("material_artifact_uuids", std::vector<std::string>{});
        meta.texture_artifact_uuids =
            root.value("texture_artifact_uuids", std::vector<std::string>{});
        return meta.validate(error);
    } catch (const std::exception& exception) {
        fail(error, std::string("Invalid Model .meta: ") + exception.what());
        return false;
    }
}

bool save_model_source_meta(
    const ModelSourceMeta& meta,
    const std::filesystem::path& path,
    std::string* error) {
    if (!meta.validate(error)) return false;
    try {
        nlohmann::json dependencies = nlohmann::json::array();
        for (const ModelDependencyHash& dependency : meta.dependencies) {
            dependencies.push_back({
                {"path", nexus::core::path_to_utf8(dependency.path)},
                {"hash", dependency.hash},
                {"kind", dependency_kind_name(dependency.kind)}
            });
        }
        nlohmann::json root{
            {"version", meta.version},
            {"source_uuid", meta.source_uuid},
            {"source_path", nexus::core::path_to_utf8(meta.source_path)},
            {"importer", meta.importer},
            {"importer_version", meta.importer_version},
            {"source_hash", meta.source_hash},
            {"settings_hash", meta.settings_hash},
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
        fail(error, std::string("Cannot save Model .meta: ") + exception.what());
        return false;
    }
}

bool prepare_model_source_meta(
    const std::filesystem::path& source_path,
    const MeshImportSettings& settings,
    ModelImportResult& result,
    ModelSourceMeta& meta,
    std::string* error) {
    if (!result.success || !result.model) {
        fail(error, "Cannot prepare .meta for an unsuccessful model import");
        return false;
    }
    const std::filesystem::path meta_path = model_meta_path(source_path);
    std::error_code filesystem_error;
    if (std::filesystem::exists(meta_path, filesystem_error)) {
        if (!load_model_source_meta(meta_path, meta, error)) return false;
    } else {
        meta.source_uuid = generate_asset_uuid();
        // Preserve the deterministic UUIDs used before .meta existed so
        // existing Scene references continue to resolve after migration.
        meta.model_artifact_uuid = result.model->handle.uuid;
        for (const auto& mesh : result.meshes)
            meta.mesh_artifact_uuids.push_back(mesh->handle.uuid);
        for (const auto& material : result.materials)
            meta.material_artifact_uuids.push_back(material->handle.uuid);
        for (const auto& texture : result.textures)
            meta.texture_artifact_uuids.push_back(texture->handle.uuid);
    }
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
    meta.source_path = source_path.lexically_normal();
    collect_import_dependencies(source_path, result, meta.dependencies);
    ensure_ids(meta.mesh_artifact_uuids, result.meshes.size());
    ensure_ids(meta.material_artifact_uuids, result.materials.size());
    ensure_ids(meta.texture_artifact_uuids, result.textures.size());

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
    for (AssetHandle& ref : result.model->mesh_refs) if (meshes.contains(ref.uuid)) ref = meshes.at(ref.uuid);
    for (AssetHandle& ref : result.model->material_refs) if (materials.contains(ref.uuid)) ref = materials.at(ref.uuid);
    for (ModelNode& node : result.model->nodes)
        for (AssetHandle& ref : node.mesh_refs) if (meshes.contains(ref.uuid)) ref = meshes.at(ref.uuid);
    for (auto& mesh : result.meshes)
        for (SubMesh& submesh : mesh->submeshes)
            if (materials.contains(submesh.material_ref.uuid))
                submesh.material_ref = materials.at(submesh.material_ref.uuid);
    for (auto& material : result.materials)
        for (MaterialTextureBinding& binding : material->textures)
            if (textures.contains(binding.texture_ref.uuid))
                binding.texture_ref = textures.at(binding.texture_ref.uuid);
    return result.validate(error);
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
        check.reason = "Importer or Artifact schema version changed";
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
                                     uint32_t version) {
        return !uuid.empty() && artifact_identity_matches(
            artifact_root / directory / (uuid + extension),
            type, version);
    };
    if (!artifact_exists(
            meta.model_artifact_uuid, "models", ".model",
            AssetType::Model, meta.model_artifact_version)) {
        check.reason = "Model Artifact is missing or stale";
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
            geometry_dependency_changed |=
                dependency.kind == ModelDependencyKind::Geometry;
        }
    }
    if (!dependency_changed) {
        check.decision = ModelReimportDecision::Unchanged;
        check.reason = "Source, settings, dependencies, and Artifacts are unchanged";
    } else if (!geometry_dependency_changed) {
        check.decision = ModelReimportDecision::DependenciesOnly;
        check.reason = "Only Material or Texture dependencies changed";
    } else {
        check.reason = "Geometry dependency changed";
    }
    return true;
}

} // namespace nexus::assets
