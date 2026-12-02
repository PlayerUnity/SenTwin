#pragma once

#include "../AssetHandle.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace sentwin::assets {

enum class TextureDimension : uint8_t {
    Texture2D,
    TextureCube,
    Texture3D,
};

enum class TextureUsage : uint8_t {
    Unknown,
    Color,
    Normal,
    Metallic,
    Roughness,
    MetallicRoughness,
    Occlusion,
    Emissive,
    Height,
    Data,
};

enum class ColorSpace : uint8_t {
    Linear,
    Srgb,
};

enum class PixelFormat : uint8_t {
    Unknown,
    R8Unorm,
    Rg8Unorm,
    Rgba8Unorm,
    Rgba8Srgb,
    Rgba16Float,
    Bc1RgbUnorm,
    Bc1RgbSrgb,
    Bc3RgbaUnorm,
    Bc3RgbaSrgb,
    Bc5RgUnorm,
    Bc7RgbaUnorm,
    Bc7RgbaSrgb,
};

enum class TextureFilter : uint8_t {
    Nearest,
    Linear,
};

enum class TextureAddressMode : uint8_t {
    Repeat,
    MirroredRepeat,
    ClampToEdge,
    ClampToBorder,
};

struct TextureSamplerDesc {
    TextureFilter min_filter = TextureFilter::Linear;
    TextureFilter mag_filter = TextureFilter::Linear;
    TextureFilter mip_filter = TextureFilter::Linear;
    TextureAddressMode address_u = TextureAddressMode::Repeat;
    TextureAddressMode address_v = TextureAddressMode::Repeat;
    TextureAddressMode address_w = TextureAddressMode::Repeat;
    float max_anisotropy = 1.0f;

    bool validate(std::string* error = nullptr) const;
};

struct TextureMipLevel {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t depth = 1;
    uint32_t layer = 0;
    uint32_t mip_level = 0;
    uint64_t byte_offset = 0;
    uint64_t byte_size = 0;
};

struct TextureAsset {
    AssetHandle handle;
    std::string name;
    std::filesystem::path source_path;
    TextureDimension dimension = TextureDimension::Texture2D;
    TextureUsage usage = TextureUsage::Unknown;
    ColorSpace color_space = ColorSpace::Linear;
    PixelFormat format = PixelFormat::Unknown;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t depth = 1;
    uint32_t array_layers = 1;
    uint32_t mip_count = 1;
    TextureSamplerDesc sampler;
    std::vector<TextureMipLevel> mip_levels;
    std::vector<std::byte> data;

    bool validate(std::string* error = nullptr) const;
};

bool pixel_format_is_srgb(PixelFormat format);
bool texture_usage_requires_srgb(TextureUsage usage);
bool texture_usage_requires_linear(TextureUsage usage);

// Current runtime RGBA8 sampling contract. This never mutates an Artifact or
// silently reinterprets a shared image. Other formats need explicit support.
inline constexpr bool rgba8_texture_matches_sampling(PixelFormat format, ColorSpace sampling) {
    return (sampling == ColorSpace::Srgb && format == PixelFormat::Rgba8Srgb) ||
        (sampling == ColorSpace::Linear && format == PixelFormat::Rgba8Unorm);
}

} // namespace sentwin::assets
