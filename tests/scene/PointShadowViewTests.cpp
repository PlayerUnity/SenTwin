#include "scene/PointShadowView.h"
#include <glm/gtc/matrix_transform.hpp>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace sentwin::scene;
static void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main() try {
    LocalLightRenderData light;light.light.range=20;light.world_transform[3]={3,-2,5,1};
    const auto v=build_point_shadow_view(light);check(v.valid,"Point view valid");
    for(unsigned f=0;f<6;++f) {
        const auto project=[&](glm::vec3 ray){auto p=v.faces[f].world_to_shadow*glm::vec4(v.position+ray,1);return glm::vec3(p)/p.w;};
        auto d=point_shadow_directions[f];
        check(glm::length(project(d*v.near_plane)-glm::vec3(.5,.5,0))<1.e-4f,"near depth zero, center");
        check(glm::length(project(d*v.far_plane)-glm::vec3(.5,.5,1))<1.e-5f,"far depth one, center");
        const auto up=project(d*3.f+point_shadow_up[f]);check(up.y<.5f,"Up vector and Vulkan Y agree");
        auto a=point_shadow_address(v,v.position+d*3.f);check(a.valid&&a.face==f,"six centers address correct face");
        check(std::abs(a.uv_depth.z-point_shadow_projected_depth(3,v.near_plane,v.far_plane))<1.e-5,"reference projected depth");
        check(v.faces[f].light_frustum.intersects(Aabb(v.position+d*3.f-glm::vec3(.1),v.position+d*3.f+glm::vec3(.1))),"center caster included");
    }
    // All 12 cube edges, both sides, and 8 corners. A direction selected by
    // dominant axis always has valid UV/depth; do not use radial distance as Z.
    for(int a=0;a<3;++a)for(int b=a+1;b<3;++b)for(float sa:{-1.f,1.f})for(float sb:{-1.f,1.f}) {
        for(float offset:{-.00001f,0.f,.00001f}) {
            glm::vec3 ray(0);ray[a]=sa*(1+offset);ray[b]=sb;ray*=3;
            const auto address=point_shadow_address(v,v.position+ray);check(address.valid,"edge has coverage");
            const auto aabs=glm::abs(ray);const auto axis=std::max(aabs.x,std::max(aabs.y,aabs.z));
            check(std::abs(address.uv_depth.z-point_shadow_projected_depth(axis,v.near_plane,v.far_plane))<1.e-5,"edge depth uses axis not radial distance");
            const auto box=Aabb(v.position+ray-glm::vec3(.00001),v.position+ray+glm::vec3(.00001));
            check(v.faces[a*2+(sa<0)].light_frustum.intersects(box)&&v.faces[b*2+(sb<0)].light_frustum.intersects(box),"conservative edge overlap");
        }
    }
    for(float x:{-1.f,1.f})for(float y:{-1.f,1.f})for(float z:{-1.f,1.f})check(point_shadow_address(v,v.position+glm::vec3(x,y,z)*3.f).valid,"corner covered");
    check(point_shadow_face({1,1,1})==PointShadowFace::PositiveX && point_shadow_face({0,-1,-1})==PointShadowFace::NegativeY,"deterministic ties X/Y/Z");
    const std::array<glm::vec3,6> asymmetric{{{3,1,-1},{-3,1,1},{1,3,-1},{1,-3,1},{1,1,3},{-1,1,-3}}};
    for(unsigned f=0;f<6;++f){const auto a=point_shadow_address(v,v.position+asymmetric[f]);check(a.valid&&a.face==f&&glm::length(glm::vec2(a.uv_depth)-glm::vec2(2.f/3))<1.e-5,"independent off-axis UV oracle detects face flip");}
    auto rotated=light;rotated.world_transform=glm::rotate(light.world_transform,.6f,glm::vec3(0,1,0))*glm::scale(glm::mat4(1),glm::vec3(-2,3,4));
    const auto same=build_point_shadow_view(rotated);for(int i=0;i<6;++i)check(same.faces[i].world_to_shadow==v.faces[i].world_to_shadow,"Point rotation/mirror/scale do not rotate cube faces or range");
    check(!point_shadow_address(v,v.position).valid&&!point_shadow_address(v,v.position+glm::vec3(21,0,0)).valid,"center and outside sphere rejected");
    light.light.range=.001f;check(build_point_shadow_view(light).valid,"small valid range");
    light.light.range=std::numeric_limits<float>::infinity();check(!build_point_shadow_view(light).valid,"nonfinite range rejected");
    light.light.range=10;light.world_transform[0]=glm::vec4(0);check(!build_point_shadow_view(light).valid,"singular rejected");
    std::cout<<"Point six-face centers/up/edges/corners, projected depth, culling overlap and transform invariance passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
