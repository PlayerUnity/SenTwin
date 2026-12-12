#pragma once

#include "../core/AssetCoordinateSystem.h"
#include "../material/CpuMaterialAsset.h"
#include "../model/ModelAsset.h"
#include "../model/ModelMeshAsset.h"
#include "../texture/TextureAsset.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace sentwin::assets {

struct SkeletonAsset;
struct AnimationAsset;

enum class ModelSourceFormat : uint8_t {
    Unknown,
    Fbx,
    Obj,
    Gltf,
    Glb,
};

enum class ImportSeverity : uint8_t {
    Info,
    Warning,
    Error,
};

struct ImportMessage {
    ImportSeverity severity = ImportSeverity::Info;
    std::string code;
    std::string message;
    std::string source_object;
};

struct MeshImportSettings {
    bool preserve_node_hierarchy = true;
    bool triangulate = true;
    bool join_identical_vertices = true;
    bool generate_missing_normals = true;
    bool generate_missing_tangents = true;
    bool import_vertex_colors = true;
    bool use_vertex_colors = false;
    bool import_materials = true;
    bool import_textures = true;
    bool import_embedded_textures = true;
    bool import_external_textures = true;
    // Source material UUID -> explicit replacement material UUID.
    std::map<std::string, std::string> material_remaps;
    // Exact source reference -> explicit path (relative to the model or absolute).
    std::map<std::string, std::string> texture_relocations;
    bool import_skeleton = true;
    bool enable_skinning = false;
    bool enable_model_animation = false;
    bool import_animations = true;
    bool calculate_bounds = true;
    bool improve_vertex_cache_locality = true;
    bool optimize_overdraw = true;
    bool optimize_vertex_fetch = true;
    bool generate_mesh_chunks = true;
    uint32_t max_triangles_per_chunk = 16384;
    bool generate_lods = true;
    uint32_t lod_count = 4;
    float lod_reduction_ratio = 0.5f;
    float lod_target_error = 0.01f;
    bool validate_data_structure = true;
    bool split_large_meshes = false;
    uint32_t max_vertices_per_mesh = 0;
    uint32_t max_indices_per_mesh = 0;
    uint32_t max_bone_influences = 4;
    float source_unit_scale = 0.0f;
    AssetCoordinateSystem target_coordinate_system = kSenTwinAssetCoordinateSystem;

    bool validate(std::string* error = nullptr) const;
};

struct ImportStatistics {
    uint64_t source_file_bytes = 0;
    uint32_t node_count = 0;
    uint32_t mesh_count = 0;
    uint32_t submesh_count = 0;
    uint32_t chunk_count = 0;
    uint32_t lod_count = 0;
    uint32_t meshlet_count = 0;
    uint64_t vertex_count = 0;
    uint64_t index_count = 0;
    uint32_t material_count = 0;
    uint32_t texture_count = 0;
    uint32_t bone_count = 0;
    uint32_t animation_count = 0;
    double parse_milliseconds = 0.0;
    double convert_milliseconds = 0.0;
    double total_milliseconds = 0.0;
    double mesh_conversion_milliseconds = 0, material_conversion_milliseconds = 0;
    double normal_tangent_milliseconds = 0, bounds_milliseconds = 0;
    double optimization_milliseconds = 0, lod_milliseconds = 0, meshlet_milliseconds = 0;
    double texture_read_milliseconds = 0, texture_decode_milliseconds = 0, texture_mip_milliseconds = 0;
    double dependency_milliseconds = 0;
    uint64_t texture_decode_calls = 0, texture_cache_hits = 0;
};

struct ModelTextureSource {
    std::string reference;
    std::filesystem::path resolved_path;
    bool embedded = false;
    bool missing = false;
    bool enabled = true;
};

enum class ModelDependencyKind : uint8_t { Geometry, Material, Texture };

struct ModelDependencyHash {
    std::filesystem::path path;
    std::string hash;
    ModelDependencyKind kind = ModelDependencyKind::Texture;
    bool operator==(const ModelDependencyHash&) const = default;
};

struct ModelImportInput {
    std::string source_hash;
    std::string settings_hash;
    std::string meta_hash;
    std::vector<ModelDependencyHash> dependencies;
};

struct ModelImportResult {
    bool success = false;
    ModelSourceFormat source_format = ModelSourceFormat::Unknown;
    std::filesystem::path source_path;
    std::shared_ptr<ModelAsset> model;
    std::vector<std::shared_ptr<MeshAsset>> meshes;
    std::vector<std::shared_ptr<MaterialAsset>> materials;
    std::vector<std::shared_ptr<TextureAsset>> textures;
    std::shared_ptr<SkeletonAsset> skeleton;
    struct ImportedSkin {
        std::size_t mesh;
        uint32_t owner;
        std::vector<uint32_t> joint_nodes;
        std::vector<glm::mat4> inverse_binds;
    };
    std::vector<ImportedSkin> skins;
    struct ImportedAnimation {
        std::shared_ptr<AnimationAsset> clip;
        std::vector<uint32_t> source_nodes; // same order as the temporary channels
        std::string persistent_id;
    };
    std::vector<ImportedAnimation> animations;
    std::vector<ImportMessage> messages;
    std::vector<ModelTextureSource> texture_sources;
    std::vector<std::filesystem::path> material_override_sources;
    ModelImportInput input;
    // Source features, even when the corresponding import settings are disabled.
    bool has_deformation = false;
    std::vector<std::string> persistent_node_keys;
    std::map<std::string, std::string> texture_source_keys;
    ImportStatistics statistics;

    void add_message(
        ImportSeverity severity,
        std::string code,
        std::string message,
        std::string source_object = {});
    bool has_errors() const;
    bool validate(std::string* error = nullptr) const;
};

ModelSourceFormat model_source_format_from_extension(std::string_view extension);
const char* model_source_format_name(ModelSourceFormat format);

} // namespace sentwin::assets
