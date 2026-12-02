#include "SceneUIInteractionCache.h"
#include "SceneUILayoutSnapshot.h"
#include "SceneUIImageVisuals.h"
#include "SceneUIInputFields.h"
#include "SceneUIButtonHitRouting.h"
#include "SceneUIWorldCanvas.h"
#include "../../physics/PhysicsSceneBridge.h"
#include "../../scene/ColliderComponent.h"
#include <algorithm>

namespace sentwin::runtime::ui {
void SceneUIInteractionCache::invalidate() {
    layout_.invalidate();canvases_.clear();commands_.clear();fields_.clear();buttons_.clear();colliders_.clear();button_ids_.clear();
    camera_.reset();frame_={};has_scope_=false;content_=0;occlusion_ready_=false;readiness_content_=0;
}
void SceneUIInteractionCache::prepare(Scene& scene,const UIPointerScope& scope,UiVec2 extent) {
    const bool rebuild=!has_scope_||scope_!=scope||extent_!=extent||content_!=scene.content_generation();
    scope_=scope;extent_=extent;has_scope_=true;
    if(rebuild) {
        // Readiness belongs to this exact Scope/content snapshot, independently
        // of the Physics session's own monotonic generation check below.
        occlusion_ready_=false;readiness_content_=0;
        ++rebuilds_;content_=scene.content_generation();canvases_.clear();commands_.clear();buttons_.clear();colliders_.clear();button_ids_.clear();frame_={};
        const auto snapshot=capture_scene_ui_layout_snapshot(scene,scope.project_uuid,scope.scene_identity,scope.scene_generation);
        layout_.update(snapshot,extent,1,UiLayoutCollection::IncludeWorld);
        fields_=capture_scene_ui_input_fields(scene);
        auto commands=build_ui_draw_commands(layout_.entries(),capture_scene_ui_image_visuals(scene));
        route_button_hit_targets(scene,commands);append_input_field_hit_commands(layout_.entries(),fields_,commands);
        for(const auto& node:snapshot.nodes)if(node.canvas)canvases_.push_back({node.id,*node.canvas,{},{}});
        commands_=commands;
        for(const auto& c:commands) {
            const auto group=std::ranges::find(canvases_,c.canvas_id,&UiPointerCanvas::id);
            if(group!=canvases_.end())group->commands.push_back(c);
        }
        for(const auto& object:scene.game_objects())if(object&&(object->component<BoxColliderComponent>()||object->component<SphereColliderComponent>()))
            colliders_.push_back(object->id());
        for(const auto& object:scene.game_objects())if(object&&object->component<UIButtonComponent>())button_ids_.push_back(object->id());
    }
    const UiScope ui_scope{scope.project_uuid,{scope.scene_identity},runtime::AuthoringScopeGeneration{scope.scene_generation},
        runtime::PlaySessionGeneration{scope.play_session_generation},runtime::RuntimeEpoch{scope.runtime_epoch}};
    for(auto& canvas:canvases_)if(canvas.config.render_mode==UiCanvasRenderMode::WorldSpace) {
        canvas.geometry.reset();
        // Layout already validated nesting on a content rebuild. Do not call
        // the general Scene collector (which scans all objects) on pointer motion.
        const auto* object=scene.game_object(canvas.id);
        const auto* transform=object?object->component<TransformComponent>():nullptr;
        if(canvas.commands.empty()||!transform||transform->local_dirty()||transform->world_dirty())continue;
        bool published=true;auto ancestor=object->parent_id();
        for(std::size_t depth=0;ancestor.valid();++depth) {
            const auto* parent=scene.game_object(ancestor);
            if(!parent||depth>=scene.game_objects().size()||parent->component<UICanvasComponent>()){published=false;break;}
            const auto* t=parent->component<TransformComponent>();
            if(t&&(t->local_dirty()||t->world_dirty())){published=false;break;}
            ancestor=parent->parent_id();
        }
        if(!published)continue;
        const auto geometry=build_world_canvas_geometry(canvas.config,transform->world_transform(),ui_scope,canvas.id,
            scene.lifetime_generation(),transform->world_generation(),layout_.layout_generation(),scene.game_object_active_in_hierarchy(canvas.id));
        canvas.geometry=geometry?geometry.value:std::nullopt;
    }
}
void SceneUIInteractionCache::project(Scene& scene,const runtime::RuntimeCameraFrame* camera,
    const physics::PhysicsRuntimeSession* physics,const physics::PhysicsSceneBridge* bridge,UiVec2 pixel) {
    camera_=camera&&camera->extent==glm::vec2(extent_.x,extent_.y)&&camera->identity.scene_lifetime==scope_.scene_generation&&
        camera->identity.play==scope_.play_session_generation&&camera->identity.epoch==scope_.runtime_epoch ?
        std::optional(camera->projection):std::nullopt;
    frame_.prepare(scope_,canvases_,extent_,pixel,camera_?&*camera_:nullptr);
    UiColliderOcclusion occlusion;
    if(physics&&bridge&&physics->scope().project_uuid==scope_.project_uuid&&
        physics->scope().scene_identity.value==scope_.scene_identity&&
        physics->scope().play_session_generation.value()==scope_.play_session_generation&&
        physics->scope().runtime_epoch.value()==scope_.runtime_epoch) {
        if(readiness_content_!=scene.content_generation()||physics_generation_!=physics->generation().value||
            physics_steps_!=physics->completed_steps()) {
            occlusion_ready_=bridge->query_sources_current(scene,*physics,colliders_);
            readiness_content_=scene.content_generation();physics_generation_=physics->generation().value;physics_steps_=physics->completed_steps();
        }
        occlusion.available=occlusion_ready_;
        if(occlusion.available&&frame_.ray&&frame_.maximum_distance>0) {
            const auto& ray=*frame_.ray;const float origin[]{ray.origin.x,ray.origin.y,ray.origin.z};
            const float direction[]{ray.direction.x,ray.direction.y,ray.direction.z};physics::PhysicsRaycastHit hit;
            const auto query=physics->world().raycast(origin,direction,frame_.maximum_distance+1e-4f,
                physics::LayerMask::all(),physics::QueryTriggerInteraction::Ignore,hit,false);
            occlusion.available=query.success();if(hit.hit)occlusion.nearest_distance=hit.distance;
        }
    }
    frame_.resolve(occlusion);
    buttons_.clear();
    for(const auto& c:commands_) {
        if(!frame_.available(c.game_object_id))continue;
        const auto* owner=scene.game_object(c.game_object_id);const auto* button=owner?owner->component<UIButtonComponent>():nullptr;
        if(!button||!button->data().enabled||!button->data().interactable||!c.raycast_target)continue;
        if(std::ranges::any_of(buttons_,[&](const auto& b){return b.button_id==owner->id();}))continue;
        UiVec2 center{c.screen_rect.min.x+c.screen_rect.size.x*.5f,c.screen_rect.min.y+c.screen_rect.size.y*.5f};
        const auto group=std::ranges::find(canvases_,c.canvas_id,&UiPointerCanvas::id);
        if(group!=canvases_.end()&&group->config.render_mode==UiCanvasRenderMode::WorldSpace) {
            const auto projected=frame_.project_rect(owner->id(),c.screen_rect,c.transform);
            if(!projected)continue;
            center={projected->min.x+projected->size.x*.5f,projected->min.y+projected->size.y*.5f};
        }
        buttons_.push_back({owner->id(),center});
    }
}
}
