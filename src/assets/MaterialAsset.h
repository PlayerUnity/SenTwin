#pragma once

#include "AssetHandle.h"
#include "../scene/Material.h"
#include "material/CpuMaterialAsset.h"

#include <memory>
#include <string>

struct MaterialAsset {
    AssetHandle handle;
    std::string name;
    Material material;
    float opacity = 1.0f;
    sentwin::assets::AlphaMode alpha_mode = sentwin::assets::AlphaMode::Opaque;
    float alpha_cutoff = 0.5f;
    bool double_sided = false;
    bool use_vertex_colors = true; // v1 procedural Mesh compatibility
    std::vector<sentwin::assets::MaterialTextureBinding> textures;
    glm::vec3 emissive_color{1.0f}; // scene-linear factor, not a display color
    float emissive_intensity = 0.0f; // linear gain; zero disables emission
    float normal_scale = 1.0f;
    float occlusion_strength = 1.0f;
    int source_version = 1; // read provenance, not another asset identity
};

// One authored asset, projected into the existing imported CPU semantics.
inline sentwin::assets::MaterialAsset material_surface_data(const MaterialAsset& asset,
    bool imported_override = false) {
    sentwin::assets::MaterialAsset result;
    result.handle=asset.handle;result.name=asset.name;
    result.base_color={asset.material.base_color,asset.opacity};
    result.metallic=asset.material.metallic;result.roughness=asset.material.roughness;
    result.alpha_mode=asset.alpha_mode;result.alpha_cutoff=asset.alpha_cutoff;
    result.double_sided=asset.double_sided;
    result.use_vertex_colors=imported_override ? false : asset.use_vertex_colors;
    result.textures=asset.textures;
    result.emissive=asset.emissive_color*asset.emissive_intensity;
    result.normal_scale=asset.normal_scale;result.occlusion_strength=asset.occlusion_strength;
    return result;
}

struct MaterialRef {
    AssetHandle handle;
    std::shared_ptr<MaterialAsset> asset;
};

// Internal visible fallback, never a replacement for a persistent user UUID.
inline MaterialAsset make_missing_material_asset() {
    MaterialAsset asset;asset.handle.uuid="material:missing";asset.name="Missing Material (fallback)";
    asset.material.base_color={1,0,1};asset.material.roughness=1;asset.use_vertex_colors=false;
    return asset;
}
