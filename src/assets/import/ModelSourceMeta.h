#pragma once

#include "ImportTypes.h"
#include "../model/ModelPrefabSummary.h"

#include <filesystem>
#include <string>
#include <optional>
#include <vector>

namespace sentwin::assets {

inline constexpr uint32_t kModelSourceMetaVersion = 5;
// Version 10 preserves authored FBX sidedness instead of forcing two-sided
// materials. Existing imported defaults refresh through normal Reimport.
inline constexpr uint32_t kAssimpMeshImporterVersion = 10;

struct ModelIdentityEvidence {
    std::string id;
    std::string source_key;
    std::string content;
    std::string context;
    std::string anchor;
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
    std::string skeleton_artifact_uuid;
    std::vector<std::string> mesh_artifact_uuids;
    std::vector<std::string> material_artifact_uuids;
    std::vector<std::string> texture_artifact_uuids;
    // Retains decoded texture identities when processing is disabled temporarily.
    std::map<std::string, std::string> texture_identity_map;
    std::string generation;
    std::string model_prefab_uuid;
    std::string model_prefab_diagnostic;
    std::map<std::string, std::vector<ModelIdentityEvidence>> prefab_identities;
    std::map<std::string, std::filesystem::path> artifact_paths;

    bool validate(std::string* error = nullptr) const;
    ModelPrefabSummary prefab_summary() const;
};

inline constexpr char kModelGenerationDirectory[] = "model-generations";

std::filesystem::path model_owned_artifact_path(
    const ModelSourceMeta&, const std::string& uuid,
    const char* directory, const char* extension);
bool validate_model_import_input(
    const std::filesystem::path&, const MeshImportSettings&,
    const ModelImportInput&, std::string* error);
ModelImportInput snapshot_model_import_input(
    const std::filesystem::path&, const MeshImportSettings&,
    const std::vector<std::filesystem::path>& material_overrides);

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
// Both paths must be on the same volume. The destination is never unlinked.
bool replace_model_import_file(const std::filesystem::path& staged,
    const std::filesystem::path& destination, std::string* error);
bool prepare_model_source_meta(
    const std::filesystem::path& source_path,
    const MeshImportSettings& settings,
    ModelImportResult& result,
    ModelSourceMeta& meta,
    std::string* error = nullptr,
    bool generate_template = false,
    bool verified_legacy_rig_table = false,
    bool preserve_legacy_asset_ids = false);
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
