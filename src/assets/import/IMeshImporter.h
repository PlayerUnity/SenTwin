#pragma once

#include "ImportTypes.h"

#include <filesystem>
#include <string_view>

namespace sentwin::assets {

class IMeshImporter {
public:
    virtual ~IMeshImporter() = default;

    virtual const char* name() const = 0;
    virtual bool supports_extension(std::string_view extension) const = 0;
    virtual ModelSourceFormat detect_format(
        const std::filesystem::path& source_path) const = 0;
    virtual ModelImportResult import(
        const std::filesystem::path& source_path,
        const MeshImportSettings& settings) = 0;
};

} // namespace sentwin::assets
