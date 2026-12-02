#include "math/PbrLighting.h"
#include "scene/ViewDisplaySettings.h"
#include <iostream>
#include <limits>
#include <source_location>
using namespace sentwin::math::pbr;
namespace {
void check(bool v,std::source_location l=std::source_location::current()){if(!v)throw std::runtime_error("PBR reference check line "+std::to_string(l.line()));}
void near(glm::dvec3 a,glm::dvec3 b,double e=1e-10){check(glm::length(a-b)<e);}
}
int main() try {
    const glm::dvec3 N{0,0,1},white{1},gray{.5},copper{.8,.2,.1};
    const auto dielectric=evaluate(gray,0,1,N,N,N);
    near(dielectric.diffuse,glm::dvec3(.48/pi));near(dielectric.specular,glm::dvec3(.01/pi));
    near(dielectric.cosine_weighted(),glm::dvec3(.49/pi));
    const auto metal=evaluate(copper,1,1,N,N,N);near(metal.diffuse,{});near(metal.specular,copper/(4*pi));
    near(direct(gray,0,.5,N,N,N),glm::dvec3(.64/pi));
    const auto smooth=direct(gray,0,0,N,N,N);check(smooth.x>1000);near(smooth,direct(gray,0,.04,N,N,N));
    check(direct(gray,0,.2,N,unit({1,0,1}),N).x < direct(gray,0,.2,N,N,N).x);
    near(direct(gray,0,.5,N,N,-N),{});near(direct(gray,0,.5,N,{},N),{});near(direct(gray,0,.5,{},N,N),{});
    near(direct(gray,0,.5,N,-N,N),{}); // V+L zero and invalid hemisphere
    near(simple_environment(copper,1),{});near(simple_environment(gray,0,0),{});
    for(double r:{0.,.04,.1,.5,1.})for(double m:{0.,.5,1.})for(double z:{1e-8,1e-5,.01,.3,1.}) {
        const auto V=unit({std::sqrt(1-z*z),0,z}),L=unit({0,.7,1});
        const auto result=evaluate(copper,m,r,N,V,L);
        for(int channel=0;channel<3;++channel){const auto c=result.cosine_weighted()[channel];check(std::isfinite(c)&&c>=0);}
        if(z>1e-6)near(result.diffuse+result.specular,
            evaluate(copper,m,r,N,L,V).diffuse+evaluate(copper,m,r,N,L,V).specular,1e-7);
    }
    check(direct(gray,0,.4,N,N,{0,0,1})==direct(gray,0,.4,N,N,{0,0,100}));
    check(direct(gray,0,.4,N,{std::numeric_limits<double>::infinity(),0,1},N)==glm::dvec3(0));
    // Numerical hemispherical directional reflectance, midpoint quadrature.
    // Rough surfaces avoid undersampling the tiny .04 delta-like lobe.
    for(double m:{0.,.5,1.})for(double r:{.4,.7,1.}) {
        glm::dvec3 integral{};constexpr int nz=128,np=256;
        for(int i=0;i<nz;++i)for(int j=0;j<np;++j){double z=(i+.5)/nz,p=2*pi*(j+.5)/np,s=std::sqrt(1-z*z);
            integral+=direct(white,m,r,N,N,{s*std::cos(p),s*std::sin(p),z})*(2*pi/(nz*np));}
        check(glm::all(glm::lessThanEqual(integral,glm::dvec3(1.01))));
    }
    const sentwin::scene::ViewDisplaySettings display{sentwin::scene::ToneMapping::FilmicFit,0};
    const float hdr=float(direct(gray,0,.04,N,N,N).r);
    check(hdr>1 && sentwin::scene::display_transform(hdr,display)>sentwin::scene::display_transform(1,display));
    std::cout<<"GGX/exact Smith/Schlick reference, metal/dielectric/roughness/view/grazing/zero/energy/HDR passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
