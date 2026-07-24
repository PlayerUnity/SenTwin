#pragma once

#include "ImportTypes.h"
#include "ModelSourceMeta.h"

#include <filesystem>
#include <string>

namespace nexus::assets {

struct ModelImportCommitResult {
    ModelSourceMeta source_meta;
    size_t artifact_count = 0;
    uint64_t artifact_bytes = 0;
    double write_milliseconds = 0.0;
    double verify_milliseconds = 0.0;
    double publish_milliseconds = 0.0;
    double registry_milliseconds = 0.0;
    double total_milliseconds = 0.0;
};

struct ModelImportCommitOptions {
    bool write_model = true;
    bool write_meshes = true;
    bool write_materials = true;
    bool write_textures = true;
};

class ModelImportTransaction {
public:
    bool commit(
        const std::filesystem::path& project_source_path,
        const MeshImportSettings& settings,
        ModelImportResult& import_result,
        ModelImportCommitResult& result,
        std::string* error = nullptr,
        const std::filesystem::path& artifact_root = "Library/Artifacts",
        const std::filesystem::path& registry_path =
            "Library/ArtifactRegistry.nregistry",
        const ModelImportCommitOptions& options = {}) const;
};

} // namespace nexus::assets
