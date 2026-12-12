#include "../../src/assets/texture/DefaultTextureAssets.h"
#include "../../src/assets/texture/TextureMipGenerator.h"
#include "../../src/rhi/vulkan/GpuTexture.h"
#include "../../src/math/ColorSpace.h"
#include "../../src/assets/material/CpuMaterialAsset.h"

#include <cstddef>
#include <cstdint>
#include <cmath>
#include <iostream>
#include <algorithm>
#include <random>

using namespace sentwin::assets;

namespace {

bool require(bool value, const char* message) {
    if (value) return true;
    std::cerr << "FAILED: " << message << '\n';
    return false;
}

TextureAsset checker(
    ColorSpace color_space,
    PixelFormat format,
    TextureUsage usage) {
    TextureAsset result;
    result.handle.uuid = "texture:test";
    result.name = "Color Space Test";
    result.color_space = color_space;
    result.format = format;
    result.usage = usage;
    result.width = result.height = 2;
    result.data = {
        std::byte{0}, std::byte{0}, std::byte{0}, std::byte{255},
        std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255},
        std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255},
        std::byte{0}, std::byte{0}, std::byte{0}, std::byte{255}};
    result.mip_levels.push_back({2, 2, 1, 0, 0, 0, 16});
    return result;
}

// Independent pre-optimization scalar reference: no decode lookup table.
TextureAsset reference_color_mips(TextureAsset texture) {
    uint32_t width = texture.width, height = texture.height;
    size_t offset = 0;
    texture.mip_levels = {{width, height, 1, 0, 0, 0,
        static_cast<uint64_t>(width) * height * 4}};
    while (width > 1 || height > 1) {
        const uint32_t nw = std::max(1u, width / 2), nh = std::max(1u, height / 2);
        const size_t next = texture.data.size();
        texture.data.resize(next + static_cast<size_t>(nw) * nh * 4);
        for (uint32_t y = 0; y < nh; ++y) for (uint32_t x = 0; x < nw; ++x) {
            float sum[4]{};
            for (uint32_t oy = 0; oy < 2; ++oy) for (uint32_t ox = 0; ox < 2; ++ox) {
                const auto pixel = offset + (static_cast<size_t>(std::min(height - 1, y * 2 + oy)) * width +
                    std::min(width - 1, x * 2 + ox)) * 4;
                for (size_t c = 0; c < 4; ++c) {
                    float v = std::to_integer<uint8_t>(texture.data[pixel + c]) / 255.0f;
                    if (texture.format == PixelFormat::Rgba8Srgb && c < 3)
                        v = v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
                    sum[c] += v;
                }
            }
            for (size_t c = 0; c < 4; ++c) {
                float v = sum[c] / 4.0f;
                if (texture.format == PixelFormat::Rgba8Srgb && c < 3) {
                    v = std::clamp(v, 0.0f, 1.0f);
                    v = v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
                }
                texture.data[next + (static_cast<size_t>(y) * nw + x) * 4 + c] =
                    static_cast<std::byte>(std::clamp(std::lround(v * 255.0f), 0l, 255l));
            }
        }
        offset = next; width = nw; height = nh;
        texture.mip_levels.push_back({width, height, 1, 0,
            static_cast<uint32_t>(texture.mip_levels.size()), offset,
            static_cast<uint64_t>(width) * height * 4});
    }
    texture.mip_count = static_cast<uint32_t>(texture.mip_levels.size());
    return texture;
}

bool exact_mip_regression() {
    std::mt19937 random(7193);
    for (const auto dimensions : {std::pair{1u, 1u}, {1u, 33u}, {31u, 1u},
             {5u, 7u}, {64u, 64u}, {257u, 19u}}) {
        for (bool srgb : {false, true}) {
            auto input = checker(ColorSpace::Srgb, PixelFormat::Rgba8Srgb, TextureUsage::Color);
            input.width = dimensions.first; input.height = dimensions.second;
            input.format = srgb ? PixelFormat::Rgba8Srgb : PixelFormat::Rgba8Unorm;
            input.data.resize(static_cast<size_t>(input.width) * input.height * 4);
            for (size_t i = 0; i < input.data.size(); ++i)
                input.data[i] = static_cast<std::byte>(i < 1024 ? (i / 4 + i % 4 * 17) % 256 : random() % 256);
            const auto expected = reference_color_mips(input);
            if (!require(generate_texture_mips(input), "Regression mip generation failed") ||
                !require(input.data == expected.data && input.mip_count == expected.mip_count,
                    "Mip bytes differ from scalar transfer-function reference")) return false;
            for (size_t i = 0; i < input.mip_levels.size(); ++i) {
                const auto& a = input.mip_levels[i]; const auto& b = expected.mip_levels[i];
                if (!require(a.width == b.width && a.height == b.height && a.byte_offset == b.byte_offset,
                    "Mip layout differs from scalar reference")) return false;
            }
        }
    }
    return true;
}

bool default_material_sampling() {
    using sentwin::rhi::vulkan::default_material_texture_sampler;
    VkSamplerCreateInfo authored{};
    authored.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    authored.minFilter = authored.magFilter = VK_FILTER_LINEAR;
    authored.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    authored.addressModeU = VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    authored.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    authored.maxLod = 10.0f;
    authored.maxAnisotropy = 1.0f;

    const auto sampling = default_material_texture_sampler(authored, TextureDimension::Texture2D, 16.0f);
    const auto limited = default_material_texture_sampler(authored, TextureDimension::Texture2D, 4.0f);
    bool passed = require(sampling && sampling->anisotropyEnable && sampling->maxAnisotropy == 8.0f &&
        sampling->addressModeU == authored.addressModeU && sampling->addressModeV == authored.addressModeV &&
        sampling->maxLod == authored.maxLod && authored.maxAnisotropy == 1.0f,
        "An already cooked 1x material texture should use 8x with its original addressing and mips");
    passed &= require(limited && limited->maxAnisotropy == 4.0f &&
        !default_material_texture_sampler(authored, TextureDimension::Texture2D, 1.0f),
        "The default requires enabled anisotropy and respects the device limit");
    passed &= require(!default_material_texture_sampler(authored, TextureDimension::TextureCube, 16.0f),
        "Cube maps retain their authored filtering");

    auto point_sampled = authored;
    point_sampled.minFilter = VK_FILTER_NEAREST;
    auto single_mip = authored;
    single_mip.maxLod = 0.0f;
    auto custom = authored;
    custom.anisotropyEnable = VK_TRUE;
    custom.maxAnisotropy = 2.0f;
    passed &= require(!default_material_texture_sampler(point_sampled, TextureDimension::Texture2D, 16.0f) &&
        !default_material_texture_sampler(single_mip, TextureDimension::Texture2D, 16.0f) &&
        !default_material_texture_sampler(custom, TextureDimension::Texture2D, 16.0f),
        "Point-sampled, single-mip and explicitly anisotropic textures retain their authored filtering");
    return passed;
}

} // namespace

int main() {
    bool passed = true;
    passed &= exact_mip_regression();
    passed &= default_material_sampling();
    using namespace sentwin::math;
    passed &= require(std::abs(srgb_to_linear(.5f)-.21404114f)<1e-6f &&
        std::abs(linear_to_srgb(.18f)-.46135613f)<1e-6f,
        "sRGB transfer function reference samples differ");
    for (int value=0; value<=255; ++value) {
        const auto encoded=float(value)/255.f;
        passed &= require(std::abs(linear_to_srgb(srgb_to_linear(encoded))-encoded)<2e-6f,
            "sRGB roundtrip changed a source byte");
    }
    for (const auto semantic : {MaterialTextureSemantic::BaseColor, MaterialTextureSemantic::Emissive,
             MaterialTextureSemantic::Normal, MaterialTextureSemantic::Metallic, MaterialTextureSemantic::Roughness,
             MaterialTextureSemantic::MetallicRoughness, MaterialTextureSemantic::Occlusion, MaterialTextureSemantic::Height}) {
        const bool color = material_texture_is_color(semantic);
        passed &= require(color == (semantic==MaterialTextureSemantic::BaseColor || semantic==MaterialTextureSemantic::Emissive),
            "Material semantic changed sampling interpretation");
        passed &= require(rgba8_texture_matches_sampling(color?PixelFormat::Rgba8Srgb:PixelFormat::Rgba8Unorm,
            color?ColorSpace::Srgb:ColorSpace::Linear), "Matching runtime format rejected");
        passed &= require(!rgba8_texture_matches_sampling(color?PixelFormat::Rgba8Unorm:PixelFormat::Rgba8Srgb,
            color?ColorSpace::Srgb:ColorSpace::Linear), "Wrong runtime sampling interpretation accepted");
    }
    for (const auto kind : {DefaultTextureKind::BaseColor,DefaultTextureKind::Normal,DefaultTextureKind::Metallic,
             DefaultTextureKind::Roughness,DefaultTextureKind::Occlusion,DefaultTextureKind::Emissive}) {
        const auto value=create_default_texture_asset(kind);
        passed &= require(value->validate() && rgba8_texture_matches_sampling(value->format,value->color_space),
            "Default/Missing texture does not obey the sampling contract");
        if(kind==DefaultTextureKind::Normal) passed &= require(value->data[0]==std::byte{128} &&
            value->data[1]==std::byte{128} && value->data[2]==std::byte{255}, "Missing normal is not flat");
    }

    auto alpha=checker(ColorSpace::Srgb,PixelFormat::Rgba8Srgb,TextureUsage::Color);
    for(size_t i=0;i<4;++i) alpha.data[i*4+3]=std::byte{128};
    passed &= require(generate_texture_mips(alpha) && alpha.data[19]==std::byte{128},
        "Alpha was decoded/encoded as RGB during mip filtering");

    TextureAsset srgb = checker(
        ColorSpace::Srgb, PixelFormat::Rgba8Srgb,
        TextureUsage::Color);
    TextureAsset linear = checker(
        ColorSpace::Linear, PixelFormat::Rgba8Unorm,
        TextureUsage::Normal);
    passed &= require(srgb.validate(), "Valid sRGB texture was rejected");
    passed &= require(linear.validate(), "Valid Linear texture was rejected");

    TextureAsset bad_format = srgb;
    bad_format.format = PixelFormat::Rgba8Unorm;
    passed &= require(
        !bad_format.validate(),
        "sRGB color space accepted a Linear pixel format");
    TextureAsset bad_usage = linear;
    bad_usage.usage = TextureUsage::Color;
    passed &= require(
        !bad_usage.validate(),
        "Color usage accepted Linear color space");
    TextureAsset bad_data_usage = srgb;
    bad_data_usage.usage = TextureUsage::Occlusion;
    passed &= require(
        !bad_data_usage.validate(),
        "Occlusion usage accepted sRGB color space");

    std::string error;
    passed &= require(
        generate_texture_mips(srgb, &error),
        "sRGB mip generation failed");
    passed &= require(
        generate_texture_mips(linear, &error),
        "Linear mip generation failed");
    const uint8_t srgb_average =
        std::to_integer<uint8_t>(srgb.data[16]);
    const uint8_t linear_average =
        std::to_integer<uint8_t>(linear.data[16]);
    passed &= require(
        srgb_average >= 186 && srgb_average <= 189 &&
            linear_average >= 127 && linear_average <= 128,
        "Mip generation did not filter sRGB in Linear light");

    TextureAsset normal = checker(
        ColorSpace::Linear, PixelFormat::Rgba8Unorm,
        TextureUsage::Normal);
    normal.data = {
        std::byte{255}, std::byte{128}, std::byte{128}, std::byte{255},
        std::byte{128}, std::byte{255}, std::byte{128}, std::byte{255},
        std::byte{128}, std::byte{128}, std::byte{255}, std::byte{255},
        std::byte{128}, std::byte{128}, std::byte{255}, std::byte{255}};
    passed &= require(
        generate_texture_mips(normal, &error),
        "Normal-map mip generation failed");
    const float nx =
        std::to_integer<uint8_t>(normal.data[16]) / 127.5f - 1.0f;
    const float ny =
        std::to_integer<uint8_t>(normal.data[17]) / 127.5f - 1.0f;
    const float nz =
        std::to_integer<uint8_t>(normal.data[18]) / 127.5f - 1.0f;
    const float normal_length = std::sqrt(nx * nx + ny * ny + nz * nz);
    passed &= require(
        normal_length >= 0.98f && normal_length <= 1.02f,
        "Normal-map mip was averaged without renormalization");

    passed &= require(
        sentwin::rhi::vulkan::vulkan_texture_format(
            PixelFormat::Rgba8Srgb) ==
                VK_FORMAT_R8G8B8A8_SRGB &&
            sentwin::rhi::vulkan::vulkan_texture_format(
                PixelFormat::Rgba8Unorm) ==
                VK_FORMAT_R8G8B8A8_UNORM,
        "Vulkan Texture format does not preserve color space");

    return passed ? 0 : 1;
}
