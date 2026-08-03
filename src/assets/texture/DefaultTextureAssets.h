#pragma once

#include "TextureAsset.h"

#include <memory>

namespace nexus::assets {

enum class DefaultTextureKind : uint8_t {
    BaseColor,
    Normal,
    Metallic,
    Roughness,
    Occlusion,
    Emissive,
};

const char* default_texture_uuid(DefaultTextureKind kind);
std::shared_ptr<TextureAsset> create_default_texture_asset(
    DefaultTextureKind kind);

} // namespace nexus::assets
