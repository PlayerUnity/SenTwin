#pragma once

#include "AssetHandle.h"
#include "../scene/Material.h"

#include <memory>
#include <string>

struct MaterialAsset {
    AssetHandle handle;
    std::string name;
    Material material;
};

struct MaterialRef {
    AssetHandle handle;
    std::shared_ptr<MaterialAsset> asset;
};
