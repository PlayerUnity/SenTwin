#pragma once

#include "DirectionalShadowViewBuilder.h"
#include "LocalLightViewBuilder.h"
#include <array>
#include <algorithm>
#include <glm/ext/matrix_clip_space.hpp>

namespace sentwin::scene {
// Six independent 2D targets, NOT an IBL samplerCube convention. Ties select
// X, then Y, then Z. Point orientation/scale never rotate its world-axis faces.
enum class PointShadowFace : std::uint32_t { PositiveX, NegativeX, PositiveY, NegativeY, PositiveZ, NegativeZ };
inline constexpr std::array<glm::vec3,6> point_shadow_directions{{
    {1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}}};
inline constexpr std::array<glm::vec3,6> point_shadow_up{{
    {0,-1,0},{0,-1,0},{0,0,1},{0,0,-1},{0,-1,0},{0,-1,0}}};

struct PointShadowView {
    std::array<DirectionalShadowView,6> faces;
    glm::vec3 position{};
    float near_plane=0,far_plane=0;
    bool valid=false;
};
inline PointShadowFace point_shadow_face(glm::vec3 direction) noexcept {
    const auto a=glm::abs(direction);
    if(a.x>=a.y && a.x>=a.z)return direction.x>=0?PointShadowFace::PositiveX:PointShadowFace::NegativeX;
    if(a.y>=a.z)return direction.y>=0?PointShadowFace::PositiveY:PointShadowFace::NegativeY;
    return direction.z>=0?PointShadowFace::PositiveZ:PointShadowFace::NegativeZ;
}
// Depth attachment stores conventional perspective Vulkan ZO, not radial
// distance. The distance argument is abs(dominant component), NOT length(ray).
inline double point_shadow_projected_depth(double axis_distance,double near_plane,double far_plane) noexcept {
    if(!std::isfinite(axis_distance)||!std::isfinite(near_plane)||!std::isfinite(far_plane)||
       axis_distance<=0 || near_plane<=0 || far_plane<=near_plane)return 1;
    return far_plane/(far_plane-near_plane)*(1-near_plane/axis_distance);
}
inline PointShadowView build_point_shadow_view(const LocalLightRenderData& light) noexcept {
    PointShadowView out;
    if(light.kind!=LocalLightKind::Point || !light.active || !valid_local_light(light) ||
       !valid_local_light_transform(light.world_transform))return out;
    out.position=glm::vec3(light.world_transform[3]);out.far_plane=light.light.range;
    out.near_plane=std::max(.0001f,std::min(.05f,out.far_plane*.01f));
    if(!(out.near_plane<out.far_plane))return {};
    auto projection=glm::perspectiveRH_ZO(glm::radians(90.f),1.f,out.near_plane,out.far_plane);
    projection[1][1]*=-1;
    // CULLING ONLY: a small overlap guards floating-point boundary AABBs.
    // Rasterization and addressing always use the exact 90 degree projection.
    auto conservative=glm::perspectiveRH_ZO(glm::radians(90.02f),1.f,out.near_plane*.5f,out.far_plane*1.000002f);
    conservative[1][1]*=-1;
    glm::mat4 uv(1);uv[0][0]=uv[1][1]=.5f;uv[3][0]=uv[3][1]=.5f;
    for(std::size_t i=0;i<6;++i) {
        auto& face=out.faces[i];const auto d=point_shadow_directions[i];
        const auto side=glm::normalize(glm::cross(d,point_shadow_up[i]));const auto up=glm::cross(side,d);
        face.light_view=glm::mat4(1);
        for(int c=0;c<3;++c){face.light_view[c][0]=side[c];face.light_view[c][1]=up[c];face.light_view[c][2]=-d[c];}
        face.light_view[3]={-glm::dot(side,out.position),-glm::dot(up,out.position),glm::dot(d,out.position),1};
        face.light_projection=projection;face.light_view_projection=projection*face.light_view;
        face.world_to_shadow=uv*face.light_view_projection;
        for(int c=0;c<4;++c)for(int r=0;r<4;++r)if(!std::isfinite(face.world_to_shadow[c][r]))return {};
        face.light_frustum=Frustum::from_view_projection(conservative*face.light_view);face.valid=true;
    }
    out.valid=true;return out;
}
struct PointShadowAddress {std::uint32_t face=0;glm::vec3 uv_depth{};bool valid=false;};
inline PointShadowAddress point_shadow_address(const PointShadowView& view,glm::vec3 world) noexcept {
    PointShadowAddress out;if(!view.valid)return out;
    const auto ray=world-view.position;const double distance=glm::length(glm::dvec3(ray));
    if(!std::isfinite(distance)||distance<=0||distance>view.far_plane)return out;
    out.face=static_cast<std::uint32_t>(point_shadow_face(ray));
    const auto p=view.faces[out.face].world_to_shadow*glm::vec4(world,1);
    if(!std::isfinite(p.w)||p.w<view.near_plane)return out;
    out.uv_depth=glm::vec3(p)/p.w;
    out.valid=true;for(int i=0;i<3;++i)if(!std::isfinite(out.uv_depth[i])||out.uv_depth[i]<-1.e-5f||out.uv_depth[i]>1.00001f)out.valid=false;
    return out;
}
} // namespace sentwin::scene
