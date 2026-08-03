#include "../../src/assets/texture/DefaultTextureAssets.h"
#include "../../src/assets/texture/TextureMipGenerator.h"
#include "../../src/rhi/vulkan/GpuTexture.h"

#include <cstddef>
#include <cstdint>
#include <cmath>
#include <iostream>

using namespace nexus::assets;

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

} // namespace

int main() {
    bool passed = true;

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
        nexus::rhi::vulkan::vulkan_texture_format(
            PixelFormat::Rgba8Srgb) ==
                VK_FORMAT_R8G8B8A8_SRGB &&
            nexus::rhi::vulkan::vulkan_texture_format(
                PixelFormat::Rgba8Unorm) ==
                VK_FORMAT_R8G8B8A8_UNORM,
        "Vulkan Texture format does not preserve color space");

    return passed ? 0 : 1;
}
