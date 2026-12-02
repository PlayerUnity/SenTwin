#include "UIWorldPointer.h"
#include <algorithm>
#include <cmath>

namespace sentwin::runtime::ui {
namespace {
const UiCanvasPointerSample* sample_for(const UiPointerProjectionFrame& frame,const GameObjectId& canvas) {
    const auto it=std::ranges::find(frame.samples,canvas,&UiCanvasPointerSample::canvas);
    return it==frame.samples.end()?nullptr:&*it;
}
const UiPointerCanvas* canvas_for(const UiPointerProjectionFrame& frame,const GameObjectId& object) {
    for(const auto& canvas:frame.canvases)for(const auto& c:canvas.commands)
        if(c.game_object_id==object)return &canvas;
    return nullptr;
}
}
void UiPointerProjectionFrame::prepare(const UIPointerScope& s,std::span<const UiPointerCanvas> values,
    UiVec2 output,UiVec2 pointer,const math::PreparedCameraProjection* projection) {
    scope=s;canvases=values;extent=output;pixel=pointer;camera=projection;
    samples.clear();targets.clear();ray.reset();maximum_distance=0;resolved={scope,{}};
    glm::vec3 eye{};
    if(camera) {
        eye=glm::vec3(glm::inverse(camera->view_matrix())[3]);
        if(pixel.x>=0&&pixel.y>=0&&pixel.x<extent.x&&pixel.y<extent.y) {
            const auto r=math::screen_ray(*camera,{{0,0},{extent.x,extent.y}},{{pixel.x,pixel.y}});
            if(r)ray=*r.value;
        }
    }
    for(const auto& canvas:canvases) {
        UiCanvasPointerSample sample;sample.canvas=canvas.id;
        const bool world=canvas.config.render_mode==UiCanvasRenderMode::WorldSpace;
        if(!world) {sample.available=canvas.config.enabled;sample.local=pixel;}
        else if(camera&&canvas.config.world_pointer_mode==UiWorldPointerMode::ColliderBlocking&&canvas.geometry) {
            const auto& g=*canvas.geometry;
            sample.available=canvas.config.enabled&&g.visible&&g.geometry_interactable&&g.scope.project_uuid==scope.project_uuid&&
                g.scope.scene_identity.value==scope.scene_identity&&
                g.scene_lifetime==scope.scene_generation&&g.scope.play_session_generation.value()==scope.play_session_generation&&
                g.scope.runtime_epoch.value()==scope.runtime_epoch&&glm::dot(g.plane.normal,eye)+g.plane.offset>1e-6f;
            const auto center=camera->view_matrix()*glm::dvec4((glm::dvec3(g.bounds.min)+glm::dvec3(g.bounds.max))*.5,1);
            sample.view_depth=static_cast<float>(-center.z);
            if(sample.available&&ray&&glm::dot(ray->direction,g.plane.normal)<-1e-6f) {
                const auto hit=math::intersect_ray_plane(*ray,g.plane);
                if(hit) {
                    const auto visible=math::world_to_screen(*camera,{{0,0},{extent.x,extent.y}},hit.value->point);
                    if(!visible||!visible.value->in_front||!visible.value->inside_depth) {
                        samples.push_back(sample);continue;
                    }
                    const auto local=g.world_to_canvas_local*glm::vec4(hit.value->point,1);
                    if(std::isfinite(local.x)&&std::isfinite(local.y)) {
                        sample.local=UiVec2{local.x,local.y};sample.distance=hit.value->distance;
                        if(UIHitTester::hit_test(canvas.commands,*sample.local,canvas.config.world_size).valid())
                            maximum_distance=std::max(maximum_distance,hit.value->distance);
                    }
                }
            }
        }
        if(sample.available)for(const auto& c:canvas.commands)
            if(c.active&&c.raycast_target&&std::isfinite(c.color.a)&&c.color.a>0)
                targets.push_back({c.game_object_id,c.canvas_id,c.target_identity});
        samples.push_back(sample);
    }
}
void UiPointerProjectionFrame::resolve(UiColliderOcclusion occlusion) {
    resolved={scope,{}};
    const UiPointerCanvas* winner=nullptr;const UiCanvasPointerSample* winning_sample=nullptr;
    for(const auto& canvas:canvases) {
        const auto* sample=sample_for(*this,canvas.id);
        if(!sample||!sample->available||!sample->local)continue;
        const bool world=canvas.config.render_mode==UiCanvasRenderMode::WorldSpace;
        if(world&&(!occlusion.available||!sample->distance ||
            (occlusion.nearest_distance && (!std::isfinite(*occlusion.nearest_distance)||*occlusion.nearest_distance<0||
                *occlusion.nearest_distance+1e-4f<*sample->distance))))continue;
        const auto hit=UIHitTester::hit_test(canvas.commands,*sample->local,world?canvas.config.world_size:extent);
        if(!hit.valid())continue;
        bool better=!winner;
        if(winner) {
            const bool previous_world=winner->config.render_mode==UiCanvasRenderMode::WorldSpace;
            if(world!=previous_world)better=!world; // Overlay always has first refusal.
            else if(canvas.config.sort_order!=winner->config.sort_order)better=canvas.config.sort_order>winner->config.sort_order;
            else if(world&&sample->view_depth!=winning_sample->view_depth)better=sample->view_depth<winning_sample->view_depth;
            else better=canvas.id>winner->id; // Reverse the production painter's stable ID order.
        }
        if(better) {
            winner=&canvas;winning_sample=sample;
            for(const auto& c:canvas.commands)if(c.game_object_id==hit)
                resolved.hit={hit,canvas.id,c.target_identity};
        }
    }
}
std::optional<UiVec2> UiPointerProjectionFrame::point_for(const GameObjectId& object) const {
    const auto* canvas=canvas_for(*this,object);if(!canvas)return {};
    const auto* sample=sample_for(*this,canvas->id);return sample&&sample->available?sample->local:std::nullopt;
}
bool UiPointerProjectionFrame::available(const GameObjectId& object) const {
    const auto* canvas=canvas_for(*this,object);if(!canvas)return false;
    const auto* sample=sample_for(*this,canvas->id);return sample&&sample->available;
}
std::optional<UiCalculatedRect> UiPointerProjectionFrame::project_rect(const GameObjectId& object,
    UiCalculatedRect rect,const UiTransform2D& transform) const {
    const auto* canvas=canvas_for(*this,object);if(!canvas||!available(object))return {};
    const auto corners=ui_corners(rect,transform);
    if(canvas->config.render_mode==UiCanvasRenderMode::ScreenSpaceOverlay)return ui_polygon_bounds(corners);
    if(!camera||!canvas->geometry)return {};
    auto surface=std::ranges::find_if(canvas->commands,[&](const auto& c){return c.game_object_id==object&&c.input_field_surface;});
    if(surface==canvas->commands.end())surface=std::ranges::find(canvas->commands,object,&UIDrawCommand::game_object_id);
    if(surface==canvas->commands.end())return {};
    const auto clipped=ui_clipped_quad(rect,transform,surface->clip_polygon,surface->clip_rect);
    if(clipped.empty())return {};
    std::vector<UiVec2> pixels;
    for(const auto& vertex:clipped) {
        const auto world=canvas->geometry->canvas_local_to_world*glm::vec4(vertex.pixel.x,vertex.pixel.y,0,1);
        const auto p=math::world_to_screen(*camera,{{0,0},{extent.x,extent.y}},glm::vec3(world));
        if(!p||!p.value->in_front||!p.value->inside_depth)return {};
        pixels.push_back({p.value->point.pixels.x,p.value->point.pixels.y});
    }
    auto bounds=ui_polygon_bounds(pixels);
    const float right=std::min(extent.x,bounds.min.x+bounds.size.x),bottom=std::min(extent.y,bounds.min.y+bounds.size.y);
    bounds.min={std::max(0.f,bounds.min.x),std::max(0.f,bounds.min.y)};
    bounds.size={right-bounds.min.x,bottom-bounds.min.y};
    if(bounds.size.x<=0||bounds.size.y<=0)return {};
    return bounds;
}
}
