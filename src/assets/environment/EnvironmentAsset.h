#pragma once
#include "../texture/TextureAsset.h"
#include <array>
#include <functional>
#include <glm/glm.hpp>

namespace sentwin::assets {
inline constexpr uint32_t kEnvironmentAlgorithmVersion = 1;
inline constexpr uint32_t kEnvironmentParameterVersion = 1;
// Bounded offline profiles; not runtime render settings.
struct EnvironmentSettings {
    uint32_t cube_size = 128, diffuse_size = 16, lut_size = 64, samples = 128;
    bool validate(std::string* error = nullptr) const;
    bool operator==(const EnvironmentSettings&) const = default;
};
struct EnvironmentAsset {
    AssetHandle handle;
    std::string name, source_uuid, source_hash;
    std::filesystem::path source_path; // AssetsRoot-relative, diagnostic only
    uint32_t algorithm_version = kEnvironmentAlgorithmVersion;
    uint32_t parameter_version = kEnvironmentParameterVersion;
    EnvironmentSettings settings;
    AssetHandle radiance, diffuse, specular, brdf_lut;
    bool validate(std::string* error = nullptr) const;
    std::array<AssetHandle, 4> dependencies() const { return {radiance, diffuse, specular, brdf_lut}; }
};
struct LinearPanorama {
    uint32_t width = 0, height = 0;
    std::vector<glm::vec3> pixels;
    uint64_t clamped_channels = 0;
};
using EnvironmentCancel = std::function<bool()>;
// First source format: Radiance RGBE, FORMAT=32-bit_rle_rgbe, -Y height +X width.
// Decodes directly to float. No sRGB conversion, tone mapping or RGBA8 intermediate.
bool decode_environment_hdr(const std::filesystem::path&, LinearPanorama&, std::string*,
    const EnvironmentCancel& cancel = {});
glm::vec3 environment_cube_direction(uint32_t face, float u, float v);
glm::vec3 sample_environment(const LinearPanorama&, glm::vec3 direction);
glm::vec2 integrate_environment_brdf(float n_dot_v, float roughness, uint32_t samples);
float environment_mip_roughness(uint32_t mip, uint32_t mip_count);
bool validate_environment_texture(const EnvironmentAsset&, const TextureAsset&, std::string* error = nullptr);
struct EnvironmentPrepared {
    EnvironmentAsset asset;
    std::vector<TextureAsset> textures; // LUT omitted if a valid shared LUT exists
};
bool precompute_environment(const LinearPanorama&, EnvironmentAsset, bool include_lut,
    EnvironmentPrepared&, std::string*, const EnvironmentCancel& cancel = {});
} // namespace sentwin::assets
