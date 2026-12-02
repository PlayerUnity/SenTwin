#pragma once
#include "VulkanSpotShadowDepthPass.h"
namespace sentwin::rhi::vulkan {
// Current draw values only. No Asset/Component/GpuMesh pointer or owning lease.
// Handles describe the binding, but stable identity/version prove provenance.
struct PointShadowCasterDependency {
    scene::ShadowCasterKey key;
    uint64_t geometry_identity=0,alpha_generation=0;
    std::string geometry_version,alpha_uuid;
    uint32_t geometry_kind=0,lod=0;
    glm::mat4 model{1};
    VkBuffer vertex{},index{};
    VkDeviceSize vertex_offset=0,index_offset=0;
    VkIndexType index_type{};
    uint32_t first=0,count=0;
    int32_t base=0;
    bool double_sided=false,mask=false;
    float opacity=1,cutoff=0;
    uint32_t uv_set=0;
    glm::mat3 uv{1};
    bool operator==(const PointShadowCasterDependency&) const=default;
};
inline PointShadowCasterDependency point_shadow_dependency(const SpotShadowDrawItem& item) {
    PointShadowCasterDependency d;const auto& g=item.geometry;const auto& m=item.material;
    d.key=g.caster_key;d.geometry_identity=item.geometry_identity;d.geometry_version=item.geometry_version;d.geometry_kind=item.geometry_kind;d.lod=item.geometry_lod;
    d.model=g.model;d.vertex=g.vertex_buffer;d.index=g.index_buffer;d.vertex_offset=g.vertex_offset;d.index_offset=g.index_offset;
    d.index_type=g.index_type;d.first=g.first_index;d.count=g.index_count;d.base=g.vertex_offset_indices;d.double_sided=m.double_sided;
    d.mask=m.alpha_mode==assets::AlphaMode::Mask;
    if(d.mask){d.opacity=m.base_color.a;d.cutoff=m.alpha_cutoff;d.alpha_uuid=m.base_color_texture_ref.uuid;d.alpha_generation=item.alpha_generation;
        if(m.base_color_texture_ref.valid()){d.uv=m.base_color_uv.transform;d.uv_set=m.base_color_uv.texcoord_set;}}
    return d;
}
// Conservative influence-volume input, before any of the six face filters.
// Bounds are dependencies too: metadata can change culling without changing a draw.
struct PointShadowCandidateDependency {
    PointShadowCasterDependency draw;
    glm::vec3 minimum{},maximum{};
    bool operator==(const PointShadowCandidateDependency&) const=default;
};
}
