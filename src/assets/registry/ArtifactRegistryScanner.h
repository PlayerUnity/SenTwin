#pragma once

#include "AssetRegistryScanner.h"

namespace sentwin::assets {

AssetRegistryScanResult scan_artifact_registry(
    const std::filesystem::path& artifact_root);

} // namespace sentwin::assets
