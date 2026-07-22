#pragma once

#include "AssetRegistryScanner.h"

namespace nexus::assets {

AssetRegistryScanResult scan_artifact_registry(
    const std::filesystem::path& artifact_root);

} // namespace nexus::assets
