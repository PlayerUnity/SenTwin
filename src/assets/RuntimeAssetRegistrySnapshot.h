#pragma once

#include "registry/AssetRegistry.h"
#include "artifact/PersistentArtifactRegistry.h"

namespace sentwin::assets {
// Resolved by the host/package manifest, never by an Editor scanner/importer.
struct RuntimeAssetRegistrySnapshot {
    std::string project_uuid;
    AssetRegistry assets;
    AssetRegistry artifacts;
    PersistentArtifactRegistry dependencies;
};
} // namespace sentwin::assets
