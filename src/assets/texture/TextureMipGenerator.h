#pragma once

#include "TextureAsset.h"

#include <string>

namespace sentwin::assets {

// Builds a complete CPU mip chain for uncompressed RGBA8 textures.
// RGB filtering is gamma-correct for sRGB assets; alpha remains linear.
bool generate_texture_mips(TextureAsset& texture, std::string* error = nullptr);

} // namespace sentwin::assets
