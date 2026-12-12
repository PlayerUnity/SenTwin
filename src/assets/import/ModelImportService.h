#pragma once

#include "IMeshImporter.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>

namespace sentwin::assets {

enum class ExistingModelPolicy : uint8_t {
    ReuseIfIdentical,
    Reject,
    Overwrite,
};

struct ModelImportRequest {
    std::filesystem::path source_path;
    std::filesystem::path asset_root;
    // External sources are copied here; empty keeps the legacy Assets/models default.
    // Sources already in Assets are reimported in place, regardless of this field.
    std::filesystem::path destination_directory;
    std::filesystem::path artifact_root;
    std::filesystem::path artifact_registry_path;
    MeshImportSettings settings;
    bool use_saved_settings = true;
    std::map<std::string, std::filesystem::path> material_override_paths;
    ExistingModelPolicy existing_model_policy = ExistingModelPolicy::ReuseIfIdentical;
};

struct ModelImportServiceResult {
    std::filesystem::path original_source_path;
    std::filesystem::path project_source_path;
    bool source_copied = false;
    ModelImportResult import_result;

    bool success() const { return import_result.success; }
};

bool model_source_is_in_assets(const std::filesystem::path& assets_root,
    const std::filesystem::path& source_path);

class ModelImportService {
public:
    ModelImportService();

    void register_importer(std::unique_ptr<IMeshImporter> importer);
    IMeshImporter* importer_for_extension(std::string_view extension) const;
    ModelImportServiceResult import_model(const ModelImportRequest& request,
        const std::function<ModelImportInput(const std::filesystem::path&)>& capture_input = {});

private:
    std::vector<std::unique_ptr<IMeshImporter>> importers_;
};

} // namespace sentwin::assets
