#pragma once

#include "../AssetHandle.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace nexus::assets {

enum class MaterialWorkflow : uint8_t {
    MetallicRoughness,
};

enum class AlphaMode : uint8_t {
    Opaque,
    Mask,
    Blend,
};

enum class MaterialTextureSemantic : uint8_t {
    BaseColor,
    Normal,
    Metallic,
    Roughness,
    MetallicRoughness,
    Occlusion,
    Emissive,
    Height,
};

enum class TextureComponent : uint8_t {
    Zero,
    One,
    Red,
    Green,
    Blue,
    Alpha,
};

struct TextureChannelMapping {
    TextureComponent red = TextureComponent::Red;
    TextureComponent green = TextureComponent::Green;
    TextureComponent blue = TextureComponent::Blue;
    TextureComponent alpha = TextureComponent::Alpha;
};

struct MaterialTextureBinding {
    MaterialTextureSemantic semantic = MaterialTextureSemantic::BaseColor;
    AssetHandle texture_ref;
    uint32_t texcoord_set = 0;
    glm::mat3 uv_transform{1.0f};
    TextureChannelMapping channels;
    float strength = 1.0f;

    bool validate(std::string* error = nullptr) const;
};

struct MaterialAsset {
    AssetHandle handle;
    std::string name;
    MaterialWorkflow workflow = MaterialWorkflow::MetallicRoughness;
    glm::vec4 base_color{1.0f};
    float metallic = 0.0f;
    float roughness = 0.5f;
    glm::vec3 emissive{0.0f};
    float normal_scale = 1.0f;
    float occlusion_strength = 1.0f;
    AlphaMode alpha_mode = AlphaMode::Opaque;
    float alpha_cutoff = 0.5f;
    bool double_sided = false;
    // Vertex streams are retained independently of whether this material uses them.
    bool use_vertex_colors = false;
    std::vector<MaterialTextureBinding> textures;

    const MaterialTextureBinding* texture(MaterialTextureSemantic semantic) const;
    bool validate(std::string* error = nullptr) const;
};

} // namespace nexus::assets
