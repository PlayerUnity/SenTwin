#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace nexus::assets {

struct ModelAssetDeletionPreview {
    size_t models = 0;
    size_t meshes = 0;
    size_t materials = 0;
    size_t textures = 0;
    size_t shared_preserved = 0;
};

struct ModelAssetDeletionResult {
    std::string source_uuid;
    std::string model_artifact_uuid;
    std::vector<std::string> deleted_artifact_uuids;
    std::vector<std::string> preserved_shared_artifact_uuids;
};

class ModelAssetDeletionService {
public:
    bool analyze(
        const std::filesystem::path& project_source_path,
        ModelAssetDeletionPreview& preview,
        std::string* error = nullptr,
        const std::filesystem::path& registry_path =
            "Library/ArtifactRegistry.nregistry") const;
    bool remove(
        const std::filesystem::path& project_source_path,
        ModelAssetDeletionResult& result,
        std::string* error = nullptr,
        const std::filesystem::path& artifact_root = "Library/Artifacts",
        const std::filesystem::path& registry_path =
            "Library/ArtifactRegistry.nregistry") const;
};

} // namespace nexus::assets
