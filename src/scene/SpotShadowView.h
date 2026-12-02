#pragma once
#include "DirectionalShadowViewBuilder.h"
#include "LocalLightViewBuilder.h"
#include <glm/ext/matrix_clip_space.hpp>

namespace sentwin::scene {
struct SpotShadowView {
    DirectionalShadowView depth; // existing collector's light-space contract
    float near_plane=0,far_plane=0;
};
inline SpotShadowView build_spot_shadow_view(const LocalLightRenderData& light) noexcept {
    SpotShadowView out;
    if(light.kind!=LocalLightKind::Spot || !light.active || !valid_local_light(light))return out;
    const auto direction=local_light_direction(light.world_transform);if(!direction)return out;
    const glm::vec3 position(light.world_transform[3]);
    glm::vec3 up=glm::vec3(light.world_transform[1]);
    up-=*direction*glm::dot(up,*direction);
    const float length=glm::length(up);if(!std::isfinite(length)||length<1.e-8f)return out;
    up/=length;
    out.near_plane=std::max(.0001f,std::min(.05f,light.light.range*.01f));out.far_plane=light.light.range;
    if(!(out.near_plane<out.far_plane))return {};
    auto& v=out.depth;
    // Avoid loss of direction when a very large world position absorbs +dir.
    const auto side=glm::normalize(glm::cross(*direction,up));const auto orthogonal=glm::cross(side,*direction);
    v.light_view=glm::mat4(1);
    for(int i=0;i<3;++i){v.light_view[i][0]=side[i];v.light_view[i][1]=orthogonal[i];v.light_view[i][2]=-(*direction)[i];}
    v.light_view[3]={-glm::dot(side,position),-glm::dot(orthogonal,position),glm::dot(*direction,position),1};
    v.light_projection=glm::perspectiveRH_ZO(glm::radians(light.spot_angles.y),1.f,out.near_plane,out.far_plane);
    v.light_projection[1][1]*=-1;
    v.light_view_projection=v.light_projection*v.light_view;
    glm::mat4 bias(1);bias[0][0]=bias[1][1]=.5f;bias[3][0]=bias[3][1]=.5f;
    v.world_to_shadow=bias*v.light_view_projection;
    for(int c=0;c<4;++c)for(int r=0;r<4;++r)if(!std::isfinite(v.world_to_shadow[c][r]))return {};
    v.light_frustum=Frustum::from_view_projection(v.light_view_projection);v.valid=true;return out;
}
}
