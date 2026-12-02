#include "math/ViewportInteraction.h"
#include "QueryTestChecks.h"
#include <glm/gtc/matrix_transform.hpp>
#include <iostream>
#include <limits>

namespace {
using namespace sentwin::math;
using namespace sentwin::tests;
Ray legacy(const glm::mat4& vp, glm::vec2 uv) {
    const auto inv=glm::inverse(vp);
    auto a=inv*glm::vec4(uv*2.0f-1.0f,0,1), b=inv*glm::vec4(uv*2.0f-1.0f,1,1);
    a/=a.w; b/=b.w;
    return {glm::vec3(a),glm::normalize(glm::vec3(b-a))};
}
// Controlled Bounds Picking fixture: unchanged slab candidate/range ordering.
int pick(const Ray& ray) {
    int result=-1; float closest=1e20f;
    for (int i=0;i<3;++i) {
        const glm::vec3 lo(-1+i*3,-1,-8-i),hi(1+i*3,1,-6-i);
        float near=0,far=1e20f;
        for (int axis=0;axis<3;++axis) {
            if (std::abs(ray.direction[axis])<1e-7f) {
                if (ray.origin[axis]<lo[axis]||ray.origin[axis]>hi[axis]) far=-1;
            } else {
                auto a=(lo[axis]-ray.origin[axis])/ray.direction[axis],b=(hi[axis]-ray.origin[axis])/ray.direction[axis];
                near=std::max(near,std::min(a,b));far=std::min(far,std::max(a,b));
            }
        }
        if (near<=far && near<closest) {closest=near;result=i;}
    }
    return result;
}
}
int main() {
    try {
        using namespace sentwin::math; using namespace sentwin::tests;
        const ViewportPresentation p{{{100,300},{800,400}},{1920,960},true};
        const auto pixel=host_to_screen(p,{600,400});check(pixel.success(),"host maps into actual image");
        close(pixel.value->pixels,glm::vec2(1200,240),"RT pixels, no additional DPI scale");
        close(*screen_to_host(p,*pixel.value).value,glm::vec2(600,400),"host round trip");
        for (auto host : {glm::vec2(600,250),{99,500},{901,500},{600,701}})
            check(host_to_screen(p,host).status==QueryStatus::OutsideImage,"toolbar/dock/black bars rejected");
        const auto high=host_to_screen({{{200,600},{1600,800}},{1920,960},true},{1200,800});
        close(high.value->pixels,pixel.value->pixels,"200 percent host DPI maps once");
        check(!host_to_screen({p.host_image,p.output_extent,false},{600,400}),"missing RT rejected");
        check(!host_to_screen({p.host_image,{0,960},true},{600,400}),"zero RT rejected");
        for (float far : {100.0f,10000.0f,100000.0f}) {
            auto projection=glm::perspective(glm::radians(60.f),2.f,.1f,far);projection[1][1]*=-1;
            for (auto eye : {glm::vec3(0),{2,3,4}}) {
                const auto view=glm::lookAt(eye,eye+glm::normalize(glm::vec3(.1f,-.2f,-1)),glm::vec3(0,1,0));
                const auto batch=prepare_camera_projection({view,projection});check(batch.success(),"overlay batch ready");
                for (const glm::vec3 local : {glm::vec3(0,0,-.0005f),{0,0,-1},{3,2,-20},{100,0,-1},{0,0,2}}) {
                    const auto world=glm::vec3(glm::inverse(view)*glm::vec4(local,1));
                    const auto clip=projection*view*glm::vec4(world,1);
                    const auto ndc=glm::vec3(clip)/clip.w;
                    const bool legacy_visible=clip.w>.001f && std::isfinite(clip.w) &&
                        std::isfinite(ndc.x) && std::isfinite(ndc.y) && ndc.z>=0 && ndc.z<=1;
                    const auto screen=world_to_screen(*batch.value,p.host_image,world);
                    const bool current_visible=clip.w>.001f && std::isfinite(clip.w) && screen && screen.value->inside_depth;
                    check(legacy_visible==current_visible,"physics overlay keeps its old depth/w visibility policy");
                    if (legacy_visible) close(screen.value->point.pixels,
                        p.host_image.min_pixels+(glm::vec2(ndc)*.5f+.5f)*p.host_image.size_pixels,
                        "deduplicated overlay projection matches legacy formula",1e-4f);
                    check((clip.w>0)==(screen && screen.value->in_front),"drop marker keeps its old front-facing policy");
                }
                for (int y=0;y<=8;++y) for (int x=0;x<=16;++x) {
                    const glm::vec2 uv(float(x)/16,float(y)/8);
                    const auto before=legacy(projection*view,uv);
                    const auto after=viewport_ray({view,projection},{uv});
                    check(after.success(),"new Picking ray valid");
                    close(after.value->origin,before.origin,"old origin retained",2e-4f);
                    close(after.value->direction,before.direction,"old direction retained",3e-4f);
                    check(pick(*after.value)==pick(before),"same stable candidate on controlled Bounds fixture");
                    const auto combined=viewport_ray_from_view_projection(projection*view,{uv});
                    close(combined.value->direction,after.value->direction,"old ModelDrop combined matrix compatibility",3e-4f);
                }
                const auto r=host_ray({view,projection},p,{600,400});
                close(r.value->direction,viewport_ray({view,projection},{{.625f,.25f}}).value->direction,"no half-pixel offset");
                check(!host_ray({view,projection},p,{600,250}),"black bar never makes an interaction ray");
                const auto other=glm::lookAt(eye,eye+glm::vec3(1,0,0),glm::vec3(0,1,0));
                check(glm::length(viewport_ray({view,projection},{{.5f,.5f}}).value->direction-
                    viewport_ray({other,projection},{{.5f,.5f}}).value->direction)>.5f,"Scene and Game cameras remain separate");
            }
        }
        std::cout<<"Viewport mapping and unchanged Picking ray regression passed\n";
        return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
