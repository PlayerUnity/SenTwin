#include "CoordinateQueryDiagnostics.h"
#include "../math/GeometryQuery.h"
#include <imgui.h>
#include <cstdio>

namespace sentwin::editor {
void draw_coordinate_query_diagnostics(const char* name, const math::CameraProjectionView& camera,
    const math::ViewportPresentation& p) {
    using namespace math;
    const auto mouse=ImGui::GetIO().MousePos;
    const auto screen=host_to_screen(p,{mouse.x,mouse.y});
    if (!screen) return;
    const auto prepared=prepare_camera_projection(camera);
    if (!prepared) return;
    auto* draw=ImGui::GetWindowDrawList();
    const auto lo=p.host_image.min_pixels, hi=lo+p.host_image.size_pixels;
    draw->PushClipRect({lo.x,lo.y},{hi.x,hi.y},true);
    char text[320];
    const auto ray=screen_ray(*prepared.value,{{0,0},p.output_extent},*screen.value);
    const auto hit=ray ? intersect_ray_plane(*ray.value,{{0,1,0},0}) : QueryResult<RayPlaneHit>::failed(ray.status);
    std::snprintf(text,sizeof(text),"%s pixel %.2f, %.2f / %.0f x %.0f | plane Y=0 status %u",
        name,screen.value->pixels.x,screen.value->pixels.y,p.output_extent.x,p.output_extent.y,unsigned(hit.status));
    draw->AddText({lo.x+8,lo.y+55},IM_COL32(255,255,255,255),text);
    if (ray) {
        std::snprintf(text,sizeof(text),"ray %.3f %.3f %.3f -> %.3f %.3f %.3f",
            ray.value->origin.x,ray.value->origin.y,ray.value->origin.z,
            ray.value->direction.x,ray.value->direction.y,ray.value->direction.z);
        draw->AddText({lo.x+8,lo.y+75},IM_COL32(255,255,255,255),text);
    }
    if (hit) {
        const auto projected=world_to_screen(*prepared.value,{{0,0},p.output_extent},hit.value->point);
        if (projected && projected.value->in_front) {
            const auto host=screen_to_host(p,projected.value->point);
            if (host) {
                const ImVec2 point{host.value->x,host.value->y};
                draw->AddCircle(point,7,IM_COL32(40,255,120,255),24,2);
                draw->AddLine({mouse.x-10,mouse.y},{mouse.x+10,mouse.y},IM_COL32(255,70,230,255),1);
                draw->AddLine({mouse.x,mouse.y-10},{mouse.x,mouse.y+10},IM_COL32(255,70,230,255),1);
                std::snprintf(text,sizeof(text),"world %.3f %.3f %.3f | reprojection error %.4f, %.4f host pixels",
                    hit.value->point.x,hit.value->point.y,hit.value->point.z,point.x-mouse.x,point.y-mouse.y);
                draw->AddText({lo.x+8,lo.y+95},IM_COL32(40,255,120,255),text);
            }
        }
    }
    draw->PopClipRect();
}
}
