#pragma once

#include "IMeshImporter.h"

#include <filesystem>
#include <memory>
#include <string_view>
#include <vector>

namespace nexus::assets {

enum class ExistingModelPolicy : uint8_t {
    ReuseIfIdentical,
    Reject,
    Overwrite,
};

struct ModelImportRequest {
    std::filesystem::path source_path;
    std::filesystem::path asset_root;
    std::filesystem::path artifact_root;
    std::filesystem::path artifact_registry_path;
    MeshImportSettings settings;
    ExistingModelPolicy existing_model_policy = ExistingModelPolicy::ReuseIfIdentical;
};

struct ModelImportServiceResult {
    std::filesystem::path original_source_path;
    std::filesystem::path project_source_path;
    bool source_copied = false;
    ModelImportResult import_result;

    bool success() const { return import_result.success; }
};

class ModelImportService {
public:
    ModelImportService();

    void register_importer(std::unique_ptr<IMeshImporter> importer);
    IMeshImporter* importer_for_extension(std::string_view extension) const;
    ModelImportServiceResult import_model(const ModelImportRequest& request);

private:
    std::vector<std::unique_ptr<IMeshImporter>> importers_;
};

} // namespace nexus::assets
