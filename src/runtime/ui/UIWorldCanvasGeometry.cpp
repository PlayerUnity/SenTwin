#include "UIWorldCanvasGeometry.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>

namespace sentwin::runtime::ui {
namespace {
bool finite(const glm::dmat4& m) {
    for (int c=0;c<4;++c) for(int r=0;r<4;++r) if(!std::isfinite(m[c][r])) return false;
    return true;
}
double norm(const glm::dmat3& m) {
    double n=0;
    for(int c=0;c<3;++c) for(int r=0;r<3;++r) n=std::max(n,std::abs(m[c][r]));
    return n;
}
}
UiCanvasGeometryResult build_world_canvas_geometry(const UiCanvasData& data, const glm::mat4& object_world,
    const UiScope& scope, const GameObjectId& id, std::uint64_t lifetime,
    std::uint64_t transform_generation, std::uint64_t layout_generation, bool active) {
    const auto fail=[](UiCanvasGeometryStatus status){return UiCanvasGeometryResult{status,{}};};
    if(!scope.valid_authoring() || !id.valid() || !lifetime || !transform_generation)
        return fail(UiCanvasGeometryStatus::InvalidScope);
    if(!valid_canvas_data(data) || data.render_mode!=UiCanvasRenderMode::WorldSpace)
        return fail(UiCanvasGeometryStatus::InvalidData);
    const glm::dmat4 m(object_world);
    if(!finite(m) || m[0][3]!=0 || m[1][3]!=0 || m[2][3]!=0 || m[3][3]!=1)
        return fail(UiCanvasGeometryStatus::InvalidMatrix);
    const glm::dmat3 linear(m);
    const double determinant=glm::determinant(linear);
    if(!std::isfinite(determinant) || determinant==0) return fail(UiCanvasGeometryStatus::SingularMatrix);
    const auto inverse_linear=glm::inverse(linear);
    if(!std::isfinite(norm(inverse_linear)) || norm(linear)*norm(inverse_linear)>1e6)
        return fail(UiCanvasGeometryStatus::SingularMatrix);
    const double u=data.world_units_per_ui_unit;
    const auto local=glm::translate(glm::dmat4(1),glm::dvec3(-data.world_pivot.x*data.world_size.x*u,
        data.world_pivot.y*data.world_size.y*u,0))*glm::scale(glm::dmat4(1),glm::dvec3(u,-u,u));
    const auto forward=m*local;
    const auto inverse=glm::inverse(forward);
    if(!finite(forward)||!finite(inverse)||!finite(glm::dmat4(glm::mat4(forward)))||
        !finite(glm::dmat4(glm::mat4(inverse)))) return fail(UiCanvasGeometryStatus::Unrepresentable);
    UiCanvasWorldGeometry result;
    result.scope=scope; result.canvas_id=id; result.scene_lifetime=lifetime;
    result.transform_generation=transform_generation;result.layout_generation=layout_generation;
    result.canvas_local_to_world=glm::mat4(forward);result.world_to_canvas_local=glm::mat4(inverse);
    result.logical_region={{0,0},data.world_size};result.mirrored=determinant<0;
    const auto normal=glm::normalize(glm::cross(glm::dvec3(m[0]),glm::dvec3(m[1])));
    result.plane={glm::vec3(normal),static_cast<float>(-glm::dot(normal,glm::dvec3(m[3])))};
    if(!std::isfinite(result.plane.offset)) return fail(UiCanvasGeometryStatus::Unrepresentable);
    const std::array<glm::dvec2,4> points{{{0,0},{data.world_size.x,0},
        {data.world_size.x,data.world_size.y},{0,data.world_size.y}}};
    for(std::size_t i=0;i<4;++i) {
        const auto p=forward*glm::dvec4(points[i],0,1);
        const glm::vec3 v(p);
        for(int k=0;k<3;++k) if(!std::isfinite(v[k])) return fail(UiCanvasGeometryStatus::Unrepresentable);
        result.corners[i]=v;result.bounds.expand(v);
    }
    // Reject lost float precision (e.g. a tiny panel at an enormous translation).
    if(glm::length(result.corners[1]-result.corners[0])==0 ||
       glm::length(result.corners[3]-result.corners[0])==0) return fail(UiCanvasGeometryStatus::Unrepresentable);
    result.visible=data.enabled && active; result.geometry_interactable=result.visible;
    return {UiCanvasGeometryStatus::Ready,std::move(result)};
}
}
