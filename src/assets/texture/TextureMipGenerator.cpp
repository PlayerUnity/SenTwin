#include "TextureMipGenerator.h"
#include "../../math/ColorSpace.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

namespace sentwin::assets {
namespace {

// RGBA8 input has only 256 possible values. Preserve the exact conversion
// and accumulation order, but evaluate the expensive transfer function once.
const std::array<float, 256>& srgb_decode_table() {
    static const auto table = [] {
        std::array<float, 256> values{};
        for (size_t i = 0; i < values.size(); ++i)
            values[i] = sentwin::math::srgb_to_linear(static_cast<float>(i) / 255.0f);
        return values;
    }();
    return table;
}

float linear_to_srgb(float value) {
    value = std::clamp(value, 0.0f, 1.0f);
    return sentwin::math::linear_to_srgb(value);
}

void set_error(std::string* error, const char* message) {
    if (error) *error = message;
}

} // namespace

bool generate_texture_mips(TextureAsset& texture, std::string* error) {
    if (texture.dimension != TextureDimension::Texture2D ||
        texture.array_layers != 1 || texture.depth != 1) {
        set_error(error, "Mip generation currently supports single-layer Texture2D assets");
        return false;
    }
    if (texture.format != PixelFormat::Rgba8Unorm &&
        texture.format != PixelFormat::Rgba8Srgb) {
        set_error(error, "Mip generation currently supports RGBA8 textures");
        return false;
    }
    if (texture.width == 0 || texture.height == 0 ||
        texture.data.size() < static_cast<size_t>(texture.width) * texture.height * 4) {
        set_error(error, "Texture base mip data is incomplete");
        return false;
    }

    std::vector<std::byte> chain(
        texture.data.begin(),
        texture.data.begin() +
            static_cast<size_t>(texture.width) * texture.height * 4);
    std::vector<TextureMipLevel> levels;
    uint32_t width = texture.width;
    uint32_t height = texture.height;
    uint64_t offset = 0;
    const bool srgb = texture.format == PixelFormat::Rgba8Srgb;
    const bool normal_map = texture.usage == TextureUsage::Normal;
    const auto* srgb_decode = srgb ? &srgb_decode_table() : nullptr;
    levels.push_back({width, height, 1, 0, 0, 0,
        static_cast<uint64_t>(width) * height * 4});

    while (width > 1 || height > 1) {
        const uint32_t next_width = std::max(1u, width / 2);
        const uint32_t next_height = std::max(1u, height / 2);
        offset += static_cast<uint64_t>(width) * height * 4;
        const size_t old_size = chain.size();
        chain.resize(old_size + static_cast<size_t>(next_width) * next_height * 4);
        const auto* source = reinterpret_cast<const uint8_t*>(chain.data());
        auto* destination = reinterpret_cast<uint8_t*>(chain.data() + old_size);
        const uint64_t source_offset = levels.back().byte_offset;

        for (uint32_t y = 0; y < next_height; ++y) {
            for (uint32_t x = 0; x < next_width; ++x) {
                float sum[4]{};
                glm::vec3 normal_sum(0.0f);
                uint32_t samples = 0;
                for (uint32_t oy = 0; oy < 2; ++oy) {
                    for (uint32_t ox = 0; ox < 2; ++ox) {
                        const uint32_t sx = std::min(width - 1, x * 2 + ox);
                        const uint32_t sy = std::min(height - 1, y * 2 + oy);
                        const size_t pixel =
                            static_cast<size_t>(source_offset) +
                            (static_cast<size_t>(sy) * width + sx) * 4;
                        for (uint32_t channel = 0; channel < 4; ++channel) {
                            float value = source[pixel + channel] / 255.0f;
                            if (srgb && channel < 3)
                                value = (*srgb_decode)[source[pixel + channel]];
                            sum[channel] += value;
                        }
                        if (normal_map) {
                            normal_sum += glm::vec3(
                                source[pixel] / 127.5f - 1.0f,
                                source[pixel + 1] / 127.5f - 1.0f,
                                source[pixel + 2] / 127.5f - 1.0f);
                        }
                        ++samples;
                    }
                }
                const size_t target =
                    (static_cast<size_t>(y) * next_width + x) * 4;
                if (normal_map) {
                    const float length_squared =
                        glm::dot(normal_sum, normal_sum);
                    const glm::vec3 filtered = length_squared > 1.0e-12f
                        ? glm::normalize(normal_sum)
                        : glm::vec3(0.0f, 0.0f, 1.0f);
                    for (uint32_t channel = 0; channel < 3; ++channel) {
                        destination[target + channel] = static_cast<uint8_t>(
                            std::clamp(std::lround(
                                (filtered[channel] * 0.5f + 0.5f) * 255.0f),
                                0l, 255l));
                    }
                    destination[target + 3] = static_cast<uint8_t>(
                        std::clamp(std::lround(
                            sum[3] / static_cast<float>(samples) * 255.0f),
                            0l, 255l));
                    continue;
                }
                for (uint32_t channel = 0; channel < 4; ++channel) {
                    float value = sum[channel] / static_cast<float>(samples);
                    if (srgb && channel < 3) value = linear_to_srgb(value);
                    destination[target + channel] = static_cast<uint8_t>(
                        std::clamp(std::lround(value * 255.0f), 0l, 255l));
                }
            }
        }
        width = next_width;
        height = next_height;
        levels.push_back({width, height, 1, 0,
            static_cast<uint32_t>(levels.size()), offset,
            static_cast<uint64_t>(width) * height * 4});
    }

    texture.data = std::move(chain);
    texture.mip_levels = std::move(levels);
    texture.mip_count = static_cast<uint32_t>(texture.mip_levels.size());
    return true;
}

} // namespace sentwin::assets
