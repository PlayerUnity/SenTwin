#pragma once

#include "IMeshImporter.h"

namespace sentwin::assets {

class AssimpMeshImporter final : public IMeshImporter {
public:
    const char* name() const override;
    bool supports_extension(std::string_view extension) const override;
    ModelSourceFormat detect_format(
        const std::filesystem::path& source_path) const override;
    ModelImportResult import(
        const std::filesystem::path& source_path,
        const MeshImportSettings& settings) override;
};

} // namespace sentwin::assets
