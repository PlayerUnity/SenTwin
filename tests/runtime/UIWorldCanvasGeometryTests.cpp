#include "runtime/ui/UIWorldCanvasGeometry.h"
#include "runtime/ui/UIRuntimeLayoutSystem.h"
#include "scene/UICanvasSerialization.h"
#include <glm/gtc/matrix_transform.hpp>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace sentwin::runtime::ui;
static void check(bool value,const char* why){if(!value)throw std::runtime_error(why);}
int main() try {
    UiCanvasData data;
    check(data.render_mode==UiCanvasRenderMode::ScreenSpaceOverlay,"old default");
    check(sentwin::scene::read_canvas_world_fields(nlohmann::json::object(),1,data),"legacy read");
    data.render_mode=UiCanvasRenderMode::WorldSpace;data.world_size={800,600};
    UiScope scope{"project",sentwin::runtime::SceneIdentity{"scene"},sentwin::runtime::AuthoringScopeGeneration{1},{},{}};
    const auto id=GameObjectId::from_string("canvas");
    auto build=[&](glm::mat4 matrix=glm::mat4(1)){return build_world_canvas_geometry(data,matrix,scope,id,1,1,1,true);};
    const auto identity=build();check(bool(identity),"identity build");
    data.enabled=false;check(build()&&!build().value->visible&&!build().value->geometry_interactable,"disabled Canvas");data.enabled=true;
    const auto inactive=build_world_canvas_geometry(data,glm::mat4(1),scope,id,1,1,1,false);
    check(inactive&&!inactive.value->visible,"inactive parent");
    check(glm::length(identity.value->corners[0]-glm::vec3(-4,3,0))<1e-5,"unit mapping/pivot/Y");
    check(glm::length(glm::vec3(identity.value->world_to_canvas_local*glm::vec4(-4,3,0,1)))<1e-4,"inverse mapping");
    const auto parent=glm::translate(glm::mat4(1),{5,7,9})*
        glm::rotate(glm::mat4(1),.7f,glm::vec3(0,1,0))*glm::scale(glm::mat4(1),{2,3,4});
    const auto transformed=build(parent);check(bool(transformed),"parent TRS");
    check(glm::length(transformed.value->corners[0]-glm::vec3(parent*glm::vec4(-4,3,0,1)))<1e-4,"one parent application");
    check(transformed.value->bounds.valid() && std::abs(glm::length(transformed.value->plane.normal)-1)<1e-5,"bounds/normal");
    const auto mirrored=build(glm::scale(glm::mat4(1),{-1,2,1}));
    check(mirrored && mirrored.value->mirrored && mirrored.value->plane.normal.z<0,"negative scale/front");
    auto shear=parent;shear[1]+=shear[0]*.5f;check(bool(build(shear)),"affine shear supported");
    check(!build(glm::scale(glm::mat4(1),{1,0,1})),"zero scale rejected");
    auto invalid=parent;invalid[0][0]=std::numeric_limits<float>::infinity();check(!build(invalid),"nonfinite matrix");
    invalid=glm::mat4(1);invalid[0][3]=.1f;check(!build(invalid),"perspective transform rejected");
    data.world_units_per_ui_unit=0;check(!build(),"zero units");data.world_units_per_ui_unit=.01f;
    data.world_size.x=std::numeric_limits<float>::quiet_NaN();check(!build(),"NaN size");data.world_size={800,600};
    nlohmann::json j;sentwin::scene::write_canvas_world_fields(j,data);UiCanvasData loaded;
    check(sentwin::scene::read_canvas_world_fields(j,2,loaded)&&loaded==data,"world fields roundtrip");
    check(!sentwin::scene::read_canvas_world_fields(j,1,loaded),"v1 cannot smuggle world fields");
    UIRuntimeLayoutSystem layout;
    UiLayoutSceneSnapshot snapshot{"project","scene",1,{{id,{},0,true,data,{}}}};
    UiLayoutNodeSnapshot child;child.id=GameObjectId::from_string("child");child.parent_id=id;child.rect=UiRectData{};
    snapshot.nodes.push_back(child);
    check(layout.update(snapshot,{800,600}).status==UiLayoutUpdateStatus::Ready&&layout.entries().empty(),"no accidental overlay/input");
    auto r=layout.update(snapshot,{800,600},1,UiLayoutCollection::WorldOnly);check(r.status==UiLayoutUpdateStatus::Ready&&layout.entries().size()==2,"world layout");
    const auto rect=layout.entries()[1].screen_rect;
    check(rect.min.x==320&&rect.min.y==280,"existing child Rect rules");
    layout.update(snapshot,{3840,2160},2,UiLayoutCollection::WorldOnly);
    check(layout.entries()[1].screen_rect.min==rect.min&&layout.entries()[1].screen_rect.size==rect.size,"world size independent of output/DPI");
    check(layout.entries()[0].render_mode==UiCanvasRenderMode::WorldSpace,"explicit coordinate domain");
    layout.update(snapshot,{0,0},1,UiLayoutCollection::WorldOnly);check(layout.entries().size()==2,"no camera/viewport needed for world layout");
    snapshot.nodes[1].canvas=data;
    r=layout.update(snapshot,{800,600},1,UiLayoutCollection::WorldOnly);
    check(layout.entries().empty()&&!r.diagnostics.empty(),"nested world explicitly rejected");
    std::cout<<"World Canvas geometry/layout/compatibility passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
