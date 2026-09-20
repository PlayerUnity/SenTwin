#include "MaterialPreviewProvider.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace nexus::editor::preview {
namespace {

using TextureMap = std::unordered_map<assets::MaterialTextureSemantic,
    MaterialPreviewTexture>;

float srgb_to_linear(float value) {
    return value <= 0.04045f ? value / 12.92f :
        std::pow((value + 0.055f) / 1.055f, 2.4f);
}

float linear_to_srgb(float value) {
    value = std::max(0.0f, value);
    return value <= 0.0031308f ? value * 12.92f :
        1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
}

glm::vec4 sample(const MaterialPreviewTexture* texture, glm::vec2 uv,
    glm::vec4 fallback, bool color) {
    if (!texture || !texture->valid()) return fallback;
    uv = glm::fract(uv);
    const auto x = std::min(texture->width - 1,
        static_cast<std::uint32_t>(uv.x * texture->width));
    const auto y = std::min(texture->height - 1,
        static_cast<std::uint32_t>((1.0f - uv.y) * texture->height));
    glm::vec4 value = texture->pixels[y * texture->width + x];
    if (color && texture->color_space == assets::ColorSpace::Srgb) {
        value.r = srgb_to_linear(value.r);
        value.g = srgb_to_linear(value.g);
        value.b = srgb_to_linear(value.b);
    }
    return value;
}

const MaterialPreviewTexture* texture_for(
    const TextureMap& textures, assets::MaterialTextureSemantic semantic) {
    const auto found = textures.find(semantic);
    return found == textures.end() ? nullptr : &found->second;
}

glm::vec4 mapped_sample(const assets::MaterialTextureBinding* binding,
    const TextureMap& textures, glm::vec2 uv, glm::vec4 fallback) {
    if (!binding) return fallback;
    const glm::vec3 transformed = binding->uv_transform * glm::vec3(uv, 1.0f);
    const auto value=sample(texture_for(textures, binding->semantic),
        glm::vec2(transformed), fallback,
        binding->semantic==assets::MaterialTextureSemantic::BaseColor ||
        binding->semantic==assets::MaterialTextureSemantic::Emissive);
    const auto channel=[&](assets::TextureComponent component) {
        switch(component) {
        case assets::TextureComponent::Zero:return 0.f;
        case assets::TextureComponent::One:return 1.f;
        case assets::TextureComponent::Red:return value.r;
        case assets::TextureComponent::Green:return value.g;
        case assets::TextureComponent::Blue:return value.b;
        case assets::TextureComponent::Alpha:return value.a;
        } return 0.f;
    };
    // Missing textures retain semantic defaults, including a flat tangent normal.
    if(!texture_for(textures,binding->semantic)) return fallback;
    return {channel(binding->channels.red),channel(binding->channels.green),
        channel(binding->channels.blue),channel(binding->channels.alpha)};
}

glm::vec3 background(glm::vec2 position) {
    const float gradient = glm::clamp(position.y * 0.35f + 0.55f, 0.0f, 1.0f);
    return glm::mix(glm::vec3(0.055f, 0.065f, 0.08f),
        glm::vec3(0.18f, 0.20f, 0.23f), gradient);
}

void render_sphere(const assets::MaterialAsset& material,
    const TextureMap& textures, AssetPreviewCpuResult& result) {
    const std::uint32_t width = result.key.width;
    const std::uint32_t height = result.key.height;
    result.width = width;
    result.height = height;
    result.rgba8_pixels.resize(static_cast<std::size_t>(width) * height * 4);
    const glm::vec3 light = glm::normalize(glm::vec3(-0.45f, 0.7f, 0.55f));
    const glm::vec3 view(0.0f, 0.0f, 1.0f);
    const glm::vec3 light_color(4.2f);
    constexpr float radius = 0.82f;

    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const glm::vec2 p(
                (2.0f * (x + 0.5f) / width - 1.0f),
                (1.0f - 2.0f * (y + 0.5f) / height));
            glm::vec3 color = background(p);
            float alpha = 1.0f;
            const float r2 = glm::dot(p, p);
            if (r2 <= radius * radius) {
                glm::vec3 normal(p / radius,
                    std::sqrt(std::max(0.0f, 1.0f - r2 / (radius * radius))));
                const glm::vec2 uv(
                    0.5f + std::atan2(normal.z, normal.x) /
                        (2.0f * 3.14159265359f),
                    0.5f - std::asin(glm::clamp(normal.y, -1.0f, 1.0f)) /
                        3.14159265359f);
                const auto* base_binding = material.texture(
                    assets::MaterialTextureSemantic::BaseColor);
                const glm::vec4 base_tex = mapped_sample(base_binding,
                    textures, uv, glm::vec4(1.0f));
                const glm::vec4 base = material.base_color * base_tex;
                alpha = base.a;
                if (material.alpha_mode == assets::AlphaMode::Mask &&
                    alpha < material.alpha_cutoff) {
                    alpha = 0.0f;
                } else {
                    const auto* normal_binding = material.texture(
                        assets::MaterialTextureSemantic::Normal);
                    if (normal_binding) {
                        glm::vec3 tangent_normal = glm::vec3(mapped_sample(
                            normal_binding, textures, uv,
                            glm::vec4(0.5f, 0.5f, 1.0f, 1.0f))) * 2.0f - 1.0f;
                        tangent_normal.x *= material.normal_scale;
                        tangent_normal.y *= material.normal_scale;
                        glm::vec3 tangent(-normal.z,0.f,normal.x);
                        tangent=glm::dot(tangent,tangent)>1e-8f?glm::normalize(tangent):glm::vec3(1.f,0.f,0.f);
                        const glm::vec3 bitangent = glm::cross(normal, tangent);
                        const auto mapped=tangent * tangent_normal.x +
                            bitangent * tangent_normal.y + normal * tangent_normal.z;
                        if(glm::dot(mapped,mapped)>1e-8f) normal=glm::normalize(mapped);
                    }
                    float metallic = material.metallic;
                    float roughness = material.roughness;
                    if (const auto* packed = material.texture(
                            assets::MaterialTextureSemantic::MetallicRoughness)) {
                        const glm::vec4 mr = mapped_sample(packed, textures, uv,
                            glm::vec4(1.0f));
                        metallic *= mr.b;
                        roughness *= mr.g;
                    } else {
                        metallic *= mapped_sample(material.texture(
                            assets::MaterialTextureSemantic::Metallic), textures,
                            uv, glm::vec4(1.0f)).r;
                        roughness *= mapped_sample(material.texture(
                            assets::MaterialTextureSemantic::Roughness), textures,
                            uv, glm::vec4(1.0f)).r;
                    }
                    const float ao_sample = mapped_sample(material.texture(
                        assets::MaterialTextureSemantic::Occlusion), textures,
                        uv, glm::vec4(1.0f)).r;
                    const float ao = glm::mix(1.0f, ao_sample,
                        material.occlusion_strength);
                    const glm::vec3 emissive = material.emissive * glm::vec3(
                        mapped_sample(material.texture(
                            assets::MaterialTextureSemantic::Emissive), textures,
                            uv, glm::vec4(1.0f)));
                    const glm::vec3 half_vector = glm::normalize(light + view);
                    const float ndotl = std::max(glm::dot(normal, light), 0.0f);
                    const float ndoth = std::max(glm::dot(normal, half_vector), 0.0f);
                    const float power = glm::mix(128.0f, 2.0f,
                        glm::clamp(roughness, 0.0f, 1.0f));
                    const glm::vec3 f0 = glm::mix(glm::vec3(0.04f),
                        glm::vec3(base), metallic);
                    const glm::vec3 diffuse = glm::vec3(base) *
                        (1.0f - metallic) * (0.13f + ndotl * light_color);
                    const glm::vec3 specular = f0 * std::pow(ndoth, power) *
                        (0.4f + 1.6f * (1.0f - roughness));
                    glm::vec3 shaded = (diffuse + specular) * ao + emissive;
                    shaded = shaded / (shaded + glm::vec3(1.0f));
                    color = glm::vec3(linear_to_srgb(shaded.r),
                        linear_to_srgb(shaded.g), linear_to_srgb(shaded.b));
                    if (material.alpha_mode == assets::AlphaMode::Blend)
                        color = glm::mix(background(p), color, alpha);
                }
            }
            const std::size_t offset =
                (static_cast<std::size_t>(y) * width + x) * 4;
            result.rgba8_pixels[offset + 0] = std::byte(
                static_cast<unsigned char>(glm::clamp(color.r, 0.0f, 1.0f) * 255));
            result.rgba8_pixels[offset + 1] = std::byte(
                static_cast<unsigned char>(glm::clamp(color.g, 0.0f, 1.0f) * 255));
            result.rgba8_pixels[offset + 2] = std::byte(
                static_cast<unsigned char>(glm::clamp(color.b, 0.0f, 1.0f) * 255));
            result.rgba8_pixels[offset + 3] = std::byte(255);
        }
    }
}

} // namespace

MaterialPreviewProvider::MaterialPreviewProvider(
    std::shared_ptr<IMaterialPreviewAssetSource> source)
    : source_(std::move(source)) {}

AssetPreviewType MaterialPreviewProvider::preview_type() const noexcept {
    return AssetPreviewType::Material;
}

std::string_view MaterialPreviewProvider::provider_name() const noexcept {
    return "CPU PBR Material Sphere";
}

AssetPreviewCpuResult MaterialPreviewProvider::prepare_cpu(
    const AssetPreviewRequest& request) {
    AssetPreviewCpuResult result;
    result.key = request.key;
    result.request_generation = request.request_generation;
    if (!source_ || !request.key.valid() || request.key.width>512 || request.key.height>512 ||
        request.key.preview_type!=AssetPreviewType::Material || request.asset_type != assets::AssetType::Material) {
        result.state = AssetPreviewState::Failed;
        result.error = {AssetPreviewErrorType::InvalidRequest,
            "Material preview request is invalid.", request.key.asset_uuid,
            "Missing asset source or non-Material asset type."};
        return result;
    }
    std::string error;
    auto material = source_->load_material(request.key.asset_uuid, error);
    if (!material) {
        result.state = AssetPreviewState::Failed;
        result.error = {AssetPreviewErrorType::AssetMissing,
            "Material preview is unavailable.", request.key.asset_uuid,
            std::move(error)};
        return result;
    }
    TextureMap textures;
    for (const auto& binding : material->textures) {
        std::string texture_error;
        auto texture = source_->load_preview_texture(
            binding.texture_ref.uuid,
            std::max(request.key.width, request.key.height), texture_error);
        if (texture && texture->valid())
            textures.emplace(binding.semantic, std::move(*texture));
        // Missing/loading dependencies deliberately use semantic defaults.
    }
    render_sphere(*material, textures, result);
    result.state = AssetPreviewState::ReadyForGpu;
    return result;
}

} // namespace nexus::editor::preview
