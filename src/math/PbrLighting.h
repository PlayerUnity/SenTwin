#pragma once
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>

namespace sentwin::math::pbr {
inline constexpr double pi=3.1415926535897932384626433832795;
inline glm::dvec3 unit(glm::dvec3 v) {
    const auto scale=std::max({std::abs(v.x),std::abs(v.y),std::abs(v.z)});
    if(!std::isfinite(scale)||scale<=1e-20)return {};
    v/=scale;const auto length=glm::length(v);return std::isfinite(length)&&length>1e-6?v/length:glm::dvec3(0);
}
struct BrdfTerms {glm::dvec3 diffuse{},specular{};double no_l=0;glm::dvec3 cosine_weighted() const {return (diffuse+specular)*no_l;}};
// Double-precision CPU reference / explicitly approximate CPU preview fallback.
// Uses the unfactored exact Smith G, independently from the GPU visibility form.
inline BrdfTerms evaluate(glm::dvec3 base,double metallic,double roughness,glm::dvec3 N,glm::dvec3 V,glm::dvec3 L) {
    BrdfTerms result;
    if(!std::isfinite(metallic)||!std::isfinite(roughness))return result;
    for(int i=0;i<3;++i)if(!std::isfinite(base[i]))return result;
    base=glm::clamp(base,0.0,1.0);metallic=std::clamp(metallic,0.0,1.0);roughness=std::clamp(roughness,.04,1.0);
    N=unit(N);V=unit(V);L=unit(L);
    const double nv=std::clamp(glm::dot(N,V),0.0,1.0),nl=std::clamp(glm::dot(N,L),0.0,1.0);
    if(nv<=1e-6||nl<=1e-6)return result;
    const auto H=unit(V+L);if(glm::dot(H,H)<.5)return result;
    const double nh=std::clamp(glm::dot(N,H),0.0,1.0),vh=std::clamp(glm::dot(V,H),0.0,1.0);
    const double alpha=roughness*roughness,a2=alpha*alpha,q=(1-nh*nh)+nh*nh*a2,D=a2/(pi*q*q);
    const auto g1=[&](double x){return 2*x/(x+std::sqrt(a2+(1-a2)*x*x));};
    const auto f0=glm::mix(glm::dvec3(.04),base,metallic);
    const auto F=f0+(glm::dvec3(1)-f0)*std::pow(1-vh,5);
    result.diffuse=(glm::dvec3(1)-F)*(1-metallic)*base/pi;
    result.specular=D*g1(nv)*g1(nl)*F/(4*nv*nl);result.no_l=nl;return result;
}
inline glm::dvec3 direct(glm::dvec3 b,double m,double r,glm::dvec3 N,glm::dvec3 V,glm::dvec3 L) {return evaluate(b,m,r,N,V,L).cosine_weighted();}
inline glm::dvec3 simple_environment(glm::dvec3 b,double m,double ao=1) {
    b=glm::clamp(b,0.0,1.0);m=std::clamp(m,0.0,1.0);
    return b*(glm::dvec3(1)-glm::mix(glm::dvec3(.04),b,m))*(1-m)*.18*std::clamp(ao,0.0,1.0);
}
}
