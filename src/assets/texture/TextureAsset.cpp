#include "TextureAsset.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) {
        *error = message;
    }
}

} // namespace

namespace sentwin::assets {

bool TextureSamplerDesc::validate(std::string* error) const {
    if (!std::isfinite(max_anisotropy) || max_anisotropy < 1.0f) {
        set_error(error, "Texture sampler max_anisotropy must be finite and at least 1.0");
        return false;
    }
    return true;
}

bool TextureAsset::validate(std::string* error) const {
    if (!handle.valid()) {
        set_error(error, "TextureAsset handle cannot be empty");
        return false;
    }
    if (name.empty()) {
        set_error(error, "TextureAsset name cannot be empty");
        return false;
    }
    if (format == PixelFormat::Unknown) {
        set_error(error, "TextureAsset pixel format cannot be Unknown");
        return false;
    }
    if (width == 0 || height == 0 || depth == 0 || array_layers == 0 || mip_count == 0) {
        set_error(error, "TextureAsset dimensions, layers and mip count must be non-zero");
        return false;
    }
    if (dimension == TextureDimension::TextureCube && array_layers % 6 != 0) {
        set_error(error, "TextureCube array_layers must be a multiple of six");
        return false;
    }
    if (dimension == TextureDimension::TextureCube && (width != height || depth != 1)) {
        set_error(error, "TextureCube faces must be square and have depth one");
        return false;
    }
    if (dimension == TextureDimension::Texture2D && depth != 1) {
        set_error(error, "Texture2D depth must be one");
        return false;
    }
    if (dimension == TextureDimension::Texture3D && array_layers != 1) {
        set_error(error, "Texture3D array_layers must be one");
        return false;
    }
    if (!sampler.validate(error)) {
        return false;
    }
    if (color_space == ColorSpace::Srgb && !pixel_format_is_srgb(format)) {
        set_error(error, "sRGB TextureAsset must use an sRGB pixel format");
        return false;
    }
    if (color_space == ColorSpace::Linear && pixel_format_is_srgb(format)) {
        set_error(error, "Linear TextureAsset cannot use an sRGB pixel format");
        return false;
    }
    if (texture_usage_requires_srgb(usage) &&
        color_space != ColorSpace::Srgb) {
        set_error(error,
            "Color and Emissive TextureAsset usage requires sRGB color space");
        return false;
    }
    if (texture_usage_requires_linear(usage) &&
        color_space != ColorSpace::Linear) {
        set_error(error,
            "Data TextureAsset usage requires Linear color space");
        return false;
    }

    const uint64_t expected_level_count =
        static_cast<uint64_t>(array_layers) * static_cast<uint64_t>(mip_count);
    if (mip_levels.size() != expected_level_count) {
        set_error(error, "TextureAsset mip level table size does not match layers times mip_count");
        return false;
    }
    if (data.empty()) {
        set_error(error, "TextureAsset data cannot be empty");
        return false;
    }

    uint64_t previous_end = 0;
    for (size_t level_index = 0; level_index < mip_levels.size(); ++level_index) {
        const TextureMipLevel& level = mip_levels[level_index];
        const uint32_t expected_layer = static_cast<uint32_t>(level_index / mip_count);
        const uint32_t expected_mip = static_cast<uint32_t>(level_index % mip_count);
        if (level.layer != expected_layer || level.mip_level != expected_mip) {
            set_error(error, "Texture mip table must use layer-major, mip-minor ordering");
            return false;
        }
        if (level.layer >= array_layers || level.mip_level >= mip_count) {
            set_error(error, "Texture mip table contains an invalid layer or mip index");
            return false;
        }
        const uint32_t expected_width = std::max(1u, width >> level.mip_level);
        const uint32_t expected_height = std::max(1u, height >> level.mip_level);
        const uint32_t expected_depth = dimension == TextureDimension::Texture3D
            ? std::max(1u, depth >> level.mip_level)
            : 1u;
        if (level.width != expected_width || level.height != expected_height ||
            level.depth != expected_depth || level.byte_size == 0) {
            set_error(error, "Texture mip dimensions or byte size are invalid");
            return false;
        }
        if (level.byte_offset < previous_end) {
            set_error(error, "Texture mip byte ranges must be ordered and non-overlapping");
            return false;
        }
        if (level.byte_offset > std::numeric_limits<uint64_t>::max() - level.byte_size ||
            level.byte_offset + level.byte_size > data.size()) {
            set_error(error, "Texture mip byte range is outside TextureAsset data");
            return false;
        }
        previous_end = level.byte_offset + level.byte_size;
    }

    return true;
}

bool pixel_format_is_srgb(PixelFormat format) {
    switch (format) {
    case PixelFormat::Rgba8Srgb:
    case PixelFormat::Bc1RgbSrgb:
    case PixelFormat::Bc3RgbaSrgb:
    case PixelFormat::Bc7RgbaSrgb:
        return true;
    default:
        return false;
    }
}

bool texture_usage_requires_srgb(TextureUsage usage) {
    return usage == TextureUsage::Color ||
        usage == TextureUsage::Emissive;
}

bool texture_usage_requires_linear(TextureUsage usage) {
    switch (usage) {
    case TextureUsage::Normal:
    case TextureUsage::Metallic:
    case TextureUsage::Roughness:
    case TextureUsage::MetallicRoughness:
    case TextureUsage::Occlusion:
    case TextureUsage::Height:
    case TextureUsage::Data:
        return true;
    default:
        return false;
    }
}

} // namespace sentwin::assets
