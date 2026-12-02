#include "rhi/vulkan/InstanceBufferUpdateCache.h"
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
void check(bool value,const char* why) { if(!value)throw std::runtime_error(why); }
void near(glm::dvec3 a,glm::dvec3 b) { check(glm::length(a-b)<1e-8,"Normal/frame reference differs"); }
struct Instance { glm::mat4 model{1},normal_matrix{1}; };
struct Frame { glm::dvec3 t,b,n; bool valid=false; };
Frame frame(glm::dvec3 n,glm::dvec3 px,glm::dvec3 py,glm::dvec2 ux,glm::dvec2 uy) {
    n=glm::normalize(n);Frame f{{},{},n};
    const double d=ux.x*uy.y-ux.y*uy.x;
    if(!std::isfinite(d) || glm::length(ux)*glm::length(uy)==0 ||
        std::abs(d)<=1e-6*glm::length(ux)*glm::length(uy))return f;
    const auto raw=(px*uy.y-py*ux.y)/d,br=(py*ux.x-px*uy.x)/d;
    const auto projected=raw-n*glm::dot(n,raw);
    if(glm::length(projected)<=1e-6*glm::length(raw))return f;
    f.t=glm::normalize(projected);const auto axis=glm::cross(n,f.t);
    const auto h=glm::dot(axis,br);
    if(!std::isfinite(h) || std::abs(h)<=1e-6*glm::length(br))return f;
    f.b=axis*(h<0?-1.:1.);f.valid=true;return f;
}
}
int main() try {
    using namespace sentwin::rhi::vulkan;
    const auto n=glm::normalize(glm::vec3(1,1,1));
    const auto tangent=glm::normalize(glm::cross(n,glm::vec3(0,0,1)));
    for(const auto scale : {glm::vec3(2,.5f,3),glm::vec3(-2,.5f,3),glm::vec3(2,-.5f,-3)}) {
        auto model=glm::rotate(glm::mat4(1),.61f,glm::normalize(glm::vec3(1,2,3)));
        model=glm::scale(model,scale);model[1]+=model[0]*.3f;
        Instance instance;check(update_instance_transform(instance,model),"Production normal matrix not updated");
        const auto world_n=glm::normalize(glm::vec3(instance.normal_matrix*glm::vec4(n,0)));
        const auto world_t=glm::normalize(glm::vec3(model*glm::vec4(tangent,0)));
        check(std::abs(glm::dot(world_n,world_t))<1e-6f && std::abs(glm::length(world_n)-1)<1e-6f,
            "Nonuniform/sheared/mirrored normal is not perpendicular/normalized");
        check(!update_instance_transform(instance,model),"Unchanged normal matrix recomputed");
    }
    const glm::dvec3 z{0,0,1},x{1,0,0},y{0,1,0};
    const auto regular=frame(z,x,y,{1,0},{0,1});check(regular.valid,"Regular UV rejected");
    near(regular.t,x);near(regular.b,y);
    const auto mirror=frame(z,x,y,{-1,0},{0,1});check(mirror.valid,"Mirror UV rejected");
    near(mirror.t,-x);near(mirror.b,y);
    const auto mirrored_world=frame(z,-x,y,{1,0},{0,1});
    check(mirrored_world.valid,"Mirrored transform rejected");near(mirrored_world.t,-x);near(mirrored_world.b,y);
    const auto rotated=frame(z,x,y,{0,1},{-1,0});
    near(rotated.t,-y);near(rotated.b,x);
    const auto anisotropic=frame(z,x,y,{1e6,0},{0,1e-6});check(anisotropic.valid,"Valid anisotropic UV rejected");
    check(!frame(z,x,y,{0,0},{0,0}).valid && !frame(z,x,y,{1,1},{2,2}).valid,"Degenerate UV accepted");
    check(!frame(z,{0,0,0},{0,0,0},{1,0},{0,1}).valid,"Zero geometry accepted");
    const auto mapped=glm::normalize(regular.t*.5+regular.b*.25+regular.n);
    const auto faced=[&](bool front,double parity) {return (front?1.:-1.)*parity<0?-mapped:mapped;};
    near(faced(true,1),mapped);near(faced(false,-1),mapped);
    near(faced(false,1),-mapped);near(faced(true,-1),-mapped);
    near(regular.n,glm::normalize(regular.t*0.+regular.b*0.+regular.n));
    check(glm::dot(glm::cross(mirror.n,mirror.t),mirror.b)<0,"Bitangent handedness lost");
    std::cout<<"Production normal matrix and reference TBN: nonuniform/mirror/shear, UV rotation/handedness/degeneracy/flat passed\n";
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
