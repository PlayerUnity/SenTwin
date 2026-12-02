#pragma once

#include "ImportTypes.h"

#include <filesystem>
#include <string>
#include <optional>
#include <vector>

namespace sentwin::assets {

inline constexpr uint32_t kModelSourceMetaVersion = 4;
// Version 9 locks generated LOD borders so independently simplified Chunks
// remain watertight. Existing model Artifacts must be reimported.
inline constexpr uint32_t kAssimpMeshImporterVersion = 9;

enum class ModelDependencyKind : uint8_t {
    Geometry,
    Material,
    Texture,
};

struct ModelDependencyHash {
    std::filesystem::path path;
    std::string hash;
    ModelDependencyKind kind = ModelDependencyKind::Texture;
};

struct ModelSourceMeta {
    uint32_t version = kModelSourceMetaVersion;
    std::string source_uuid;
    std::filesystem::path source_path;
    std::string importer = "AssimpMeshImporter";
    uint32_t importer_version = kAssimpMeshImporterVersion;
    std::string source_hash;
    std::string settings_hash;
    // Conservative host target for the current raw geometry/texture pipeline.
    // Cross-target cooking must supply a separate target identity in future.
    std::string target_platform;
    std::optional<MeshImportSettings> import_settings;
    std::vector<ModelTextureSource> texture_sources;
    uint32_t model_artifact_version = 1;
    uint32_t mesh_artifact_version = 6;
    uint32_t material_artifact_version = 1;
    uint32_t texture_artifact_version = 2;
    std::vector<ModelDependencyHash> dependencies;
    std::string model_artifact_uuid;
    std::vector<std::string> mesh_artifact_uuids;
    std::vector<std::string> material_artifact_uuids;
    std::vector<std::string> texture_artifact_uuids;
    // Retains decoded texture identities when processing is disabled temporarily.
    std::map<std::string, std::string> texture_identity_map;

    bool validate(std::string* error = nullptr) const;
};

enum class ModelReimportDecision : uint8_t {
    FullImport,
    DependenciesOnly,
    Unchanged,
};

struct ModelReimportCheck {
    ModelReimportDecision decision = ModelReimportDecision::FullImport;
    std::string reason;
};

std::filesystem::path model_meta_path(
    const std::filesystem::path& source_path);
bool load_model_source_meta(
    const std::filesystem::path& path,
    ModelSourceMeta& meta,
    std::string* error = nullptr);
bool save_model_source_meta(
    const ModelSourceMeta& meta,
    const std::filesystem::path& path,
    std::string* error = nullptr);
bool prepare_model_source_meta(
    const std::filesystem::path& source_path,
    const MeshImportSettings& settings,
    ModelImportResult& result,
    ModelSourceMeta& meta,
    std::string* error = nullptr);
std::string calculate_model_file_hash(
    const std::filesystem::path& path,
    std::string* error = nullptr);
std::string calculate_model_settings_hash(
    const MeshImportSettings& settings);
std::string model_import_target_platform();
bool evaluate_model_reimport(
    const std::filesystem::path& source_path,
    const MeshImportSettings& settings,
    const std::filesystem::path& artifact_root,
    ModelReimportCheck& check,
    std::string* error = nullptr);

} // namespace sentwin::assets
