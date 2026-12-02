#include "CpuMaterialAsset.h"

#include <cmath>
#include <unordered_set>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) {
        *error = message;
    }
}

bool finite(float value) {
    return std::isfinite(value);
}

bool finite(const glm::vec3& value) {
    return finite(value.x) && finite(value.y) && finite(value.z);
}

bool finite(const glm::vec4& value) {
    return finite(value.x) && finite(value.y) && finite(value.z) && finite(value.w);
}

bool finite(const glm::mat3& value) {
    for (int column = 0; column < 3; ++column) {
        if (!finite(value[column])) {
            return false;
        }
    }
    return true;
}

} // namespace

namespace sentwin::assets {

bool MaterialTextureBinding::validate(std::string* error) const {
    if (!texture_ref.valid()) {
        set_error(error, "Material texture binding must reference a valid TextureAsset uuid");
        return false;
    }
    if (texcoord_set > 7) {
        set_error(error, "Material texture texcoord_set must be between zero and seven");
        return false;
    }
    if (!finite(uv_transform)) {
        set_error(error, "Material texture UV transform must contain finite values");
        return false;
    }
    if (!finite(strength) || strength < 0.0f) {
        set_error(error, "Material texture strength must be finite and non-negative");
        return false;
    }
    return true;
}

const MaterialTextureBinding* MaterialAsset::texture(
    MaterialTextureSemantic semantic) const {
    for (const MaterialTextureBinding& binding : textures) {
        if (binding.semantic == semantic) {
            return &binding;
        }
    }
    return nullptr;
}

bool MaterialAsset::validate(std::string* error) const {
    if (!handle.valid()) {
        set_error(error, "MaterialAsset handle cannot be empty");
        return false;
    }
    if (name.empty()) {
        set_error(error, "MaterialAsset name cannot be empty");
        return false;
    }
    if (!finite(base_color) || !finite(emissive) ||
        !finite(metallic) || !finite(roughness) || !finite(normal_scale) ||
        !finite(occlusion_strength) || !finite(alpha_cutoff)) {
        set_error(error, "MaterialAsset factors must contain finite values");
        return false;
    }
    if (metallic < 0.0f || metallic > 1.0f ||
        roughness < 0.0f || roughness > 1.0f ||
        occlusion_strength < 0.0f || occlusion_strength > 1.0f ||
        alpha_cutoff < 0.0f || alpha_cutoff > 1.0f || normal_scale < 0.0f) {
        set_error(error, "MaterialAsset factors are outside their valid ranges");
        return false;
    }

    std::unordered_set<uint8_t> semantics;
    for (const MaterialTextureBinding& binding : textures) {
        if (!binding.validate(error)) {
            return false;
        }
        const uint8_t semantic = static_cast<uint8_t>(binding.semantic);
        if (!semantics.insert(semantic).second) {
            set_error(error, "MaterialAsset contains more than one texture for the same semantic");
            return false;
        }
    }

    const bool has_packed_metallic_roughness =
        texture(MaterialTextureSemantic::MetallicRoughness) != nullptr;
    if (has_packed_metallic_roughness &&
        (texture(MaterialTextureSemantic::Metallic) != nullptr ||
         texture(MaterialTextureSemantic::Roughness) != nullptr)) {
        set_error(error,
            "MaterialAsset cannot use packed and separate metallic/roughness textures together");
        return false;
    }

    return true;
}

} // namespace sentwin::assets
