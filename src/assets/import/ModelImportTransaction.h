#pragma once

#include "ImportTypes.h"
#include "ModelSourceMeta.h"

#include <filesystem>
#include <functional>
#include <string>

namespace sentwin::assets {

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
    std::filesystem::path asset_root;
    std::function<bool()> scope_current;
    enum class Stage { Artifacts, Registry, SourceMeta };
    // Called at the real publication boundaries. False rejects the candidate.
    std::function<bool(Stage)> allow_publication;
};

class ModelImportTransaction {
public:
    bool commit(
        const std::filesystem::path& project_source_path,
        const MeshImportSettings& settings,
        ModelImportResult& import_result,
        ModelImportCommitResult& result,
        std::string* error,
        const std::filesystem::path& artifact_root,
        const std::filesystem::path& registry_path,
        const ModelImportCommitOptions& options = {}) const;
};

} // namespace sentwin::assets
