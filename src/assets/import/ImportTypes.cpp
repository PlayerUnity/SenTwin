#include "ImportTypes.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <unordered_set>
#include <utility>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) {
        *error = message;
    }
}

std::string normalized_extension(std::string_view extension) {
    std::string result(extension);
    if (!result.empty() && result.front() == '.') {
        result.erase(result.begin());
    }
    std::transform(result.begin(), result.end(), result.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
    return result;
}

template <typename AssetT>
bool validate_asset_collection(
    const std::vector<std::shared_ptr<AssetT>>& assets,
    const char* collection_name,
    std::string* error) {
    std::unordered_set<std::string> uuids;
    for (const std::shared_ptr<AssetT>& asset : assets) {
        if (!asset) {
            set_error(error, std::string(collection_name) + " contains a null asset");
            return false;
        }
        if (!asset->validate(error)) {
            return false;
        }
        if (!uuids.insert(asset->handle.uuid).second) {
            set_error(error, std::string(collection_name) + " contains duplicate uuid '" +
                asset->handle.uuid + "'");
            return false;
        }
    }
    return true;
}

} // namespace

namespace sentwin::assets {

bool MeshImportSettings::validate(std::string* error) const {
    for (const auto& [source, target] : material_remaps) {
        if (source.empty() || target.empty()) { set_error(error, "Material mappings require two UUIDs"); return false; }
    }
    for (const auto& [source, target] : texture_relocations) {
        if (source.empty() || target.empty()) { set_error(error, "Texture relocations require an exact reference and path"); return false; }
    }
    if (!std::isfinite(source_unit_scale) || source_unit_scale < 0.0f) {
        set_error(error, "source_unit_scale must be finite and non-negative");
        return false;
    }
    if (!std::isfinite(target_coordinate_system.meters_per_unit) ||
        target_coordinate_system.meters_per_unit <= 0.0f) {
        set_error(error, "Target coordinate system meters_per_unit must be finite and positive");
        return false;
    }
    if (max_bone_influences == 0 || max_bone_influences > 8) {
        set_error(error, "max_bone_influences must be between one and eight");
        return false;
    }
    if (split_large_meshes &&
        max_vertices_per_mesh == 0 && max_indices_per_mesh == 0) {
        set_error(error,
            "Large mesh splitting requires a non-zero vertex or index threshold");
        return false;
    }
    if (generate_mesh_chunks && max_triangles_per_chunk == 0) {
        set_error(error,
            "Mesh Chunk generation requires max_triangles_per_chunk greater than zero");
        return false;
    }
    if (max_triangles_per_chunk >
        std::numeric_limits<uint32_t>::max() / 3u) {
        set_error(error, "max_triangles_per_chunk is too large");
        return false;
    }
    if (generate_lods &&
        (lod_count == 0 || lod_count > 8 ||
         !std::isfinite(lod_reduction_ratio) ||
         lod_reduction_ratio <= 0.0f || lod_reduction_ratio >= 1.0f ||
         !std::isfinite(lod_target_error) ||
         lod_target_error <= 0.0f)) {
        set_error(error, "LOD settings are outside supported limits");
        return false;
    }
    if (!triangulate) {
        set_error(error, "SenTwin CPU MeshAsset currently requires triangulated input");
        return false;
    }
    return true;
}

void ModelImportResult::add_message(
    ImportSeverity severity,
    std::string code,
    std::string message,
    std::string source_object) {
    messages.push_back(ImportMessage{
        severity,
        std::move(code),
        std::move(message),
        std::move(source_object),
    });
}

bool ModelImportResult::has_errors() const {
    return std::any_of(messages.begin(), messages.end(), [](const ImportMessage& message) {
        return message.severity == ImportSeverity::Error;
    });
}

bool ModelImportResult::validate(std::string* error) const {
    if (!success) {
        if (!has_errors()) {
            set_error(error, "Failed ModelImportResult must contain at least one error message");
            return false;
        }
        return true;
    }
    if (has_errors()) {
        set_error(error, "Successful ModelImportResult cannot contain error messages");
        return false;
    }
    if (source_format == ModelSourceFormat::Unknown) {
        set_error(error, "Successful ModelImportResult must have a known source format");
        return false;
    }
    if (source_path.empty()) {
        set_error(error, "Successful ModelImportResult must contain its source path");
        return false;
    }
    if (!model) {
        set_error(error, "Successful ModelImportResult must contain a ModelAsset");
        return false;
    }
    if (!model->validate(error)) {
        return false;
    }
    if (meshes.empty()) {
        set_error(error, "Successful ModelImportResult must contain at least one MeshAsset");
        return false;
    }
    if (!validate_asset_collection(meshes, "Imported meshes", error) ||
        !validate_asset_collection(materials, "Imported materials", error) ||
        !validate_asset_collection(textures, "Imported textures", error)) {
        return false;
    }

    std::unordered_set<std::string> imported_mesh_uuids;
    for (const auto& mesh : meshes) {
        imported_mesh_uuids.insert(mesh->handle.uuid);
    }
    for (const AssetHandle& mesh_ref : model->mesh_refs) {
        if (!imported_mesh_uuids.contains(mesh_ref.uuid)) {
            set_error(error, "ModelAsset references a MeshAsset absent from the import result");
            return false;
        }
    }

    uint64_t vertex_count = 0;
    uint64_t index_count = 0;
    uint32_t submesh_count = 0;
    uint32_t chunk_count = 0;
    uint32_t lod_count = 0;
    uint32_t meshlet_count = 0;
    for (const auto& mesh : meshes) {
        vertex_count += mesh->geometry.vertices.vertex_count();
        index_count += mesh->geometry.indices.size();
        submesh_count += static_cast<uint32_t>(mesh->submeshes.size());
        chunk_count += static_cast<uint32_t>(mesh->chunks.size());
        for (const MeshChunk& chunk : mesh->chunks) {
            lod_count += static_cast<uint32_t>(chunk.lods.size());
            for (const MeshChunk::Lod& lod : chunk.lods) {
                meshlet_count += static_cast<uint32_t>(
                    lod.meshlets.size());
            }
        }
    }
    if (statistics.node_count != model->nodes.size() ||
        statistics.mesh_count != meshes.size() ||
        statistics.submesh_count != submesh_count ||
        statistics.chunk_count != chunk_count ||
        statistics.lod_count != lod_count ||
        statistics.meshlet_count != meshlet_count ||
        statistics.vertex_count != vertex_count ||
        statistics.index_count != index_count ||
        statistics.material_count != materials.size() ||
        statistics.texture_count != textures.size() ||
        statistics.animation_count != animations.size()) {
        set_error(error, "ImportStatistics does not match the imported asset collections");
        return false;
    }
    if (!std::isfinite(statistics.parse_milliseconds) ||
        !std::isfinite(statistics.convert_milliseconds) ||
        !std::isfinite(statistics.total_milliseconds) ||
        statistics.parse_milliseconds < 0.0 ||
        statistics.convert_milliseconds < 0.0 ||
        statistics.total_milliseconds < 0.0) {
        set_error(error, "ImportStatistics timings must be finite and non-negative");
        return false;
    }

    return true;
}

ModelSourceFormat model_source_format_from_extension(std::string_view extension) {
    const std::string normalized = normalized_extension(extension);
    if (normalized == "fbx") {
        return ModelSourceFormat::Fbx;
    }
    if (normalized == "obj") {
        return ModelSourceFormat::Obj;
    }
    if (normalized == "gltf") {
        return ModelSourceFormat::Gltf;
    }
    if (normalized == "glb") {
        return ModelSourceFormat::Glb;
    }
    return ModelSourceFormat::Unknown;
}

const char* model_source_format_name(ModelSourceFormat format) {
    switch (format) {
    case ModelSourceFormat::Fbx:
        return "FBX";
    case ModelSourceFormat::Obj:
        return "OBJ";
    case ModelSourceFormat::Gltf:
        return "glTF";
    case ModelSourceFormat::Glb:
        return "GLB";
    case ModelSourceFormat::Unknown:
        return "Unknown";
    }
    return "Unknown";
}

} // namespace sentwin::assets
