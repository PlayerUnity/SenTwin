#include "runtime/ui/UIRuntimeLayoutSystem.h"
#include "runtime/ui/UITextLayout.h"
#include "math/CoordinateQuery.h"
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <chrono>
#include <iostream>
#include <stdexcept>

using namespace sentwin::runtime::ui;
namespace {
void require(bool ok,const char* message) { if(!ok)throw std::runtime_error(message); }
constexpr std::size_t world_count=32,overlay_count=4;
UiLayoutSceneSnapshot scene() {
    UiLayoutSceneSnapshot s{"cache-project","cache-scene",1,{}};
    UiLayoutNodeSnapshot root;root.id=GameObjectId("world");root.canvas=UiCanvasData{};
    root.canvas->render_mode=UiCanvasRenderMode::WorldSpace;root.canvas->world_size={800,600};s.nodes.push_back(root);
    for(std::size_t i=0;i<world_count;++i) {
        UiLayoutNodeSnapshot node;node.id=GameObjectId("world-text-"+std::to_string(i));node.parent_id=root.id;
        node.sibling_index=i;node.rect=UiRectData{};node.rect->size_delta={160,30};
        node.rect->anchored_position={float(i%4)*160-240,float(i/4)*40-140};s.nodes.push_back(node);
    }
    root.id=GameObjectId("overlay");root.canvas=UiCanvasData{};root.sibling_index=1;s.nodes.push_back(root);
    for(std::size_t i=0;i<overlay_count;++i) {
        UiLayoutNodeSnapshot node;node.id=GameObjectId("overlay-text-"+std::to_string(i));node.parent_id=root.id;
        node.sibling_index=i;node.rect=UiRectData{};node.rect->size_delta={160,30};s.nodes.push_back(node);
    }
    return s;
}
}
int main()try {
    const auto font=RuntimeFontFace::load(std::filesystem::path(SENTWIN_TEST_FONT_ROOT)/"Inter-Regular.otf");
    require(bool(font),"actual font missing");RuntimeGlyphAtlas atlas(font,nullptr,512,4);
    auto snapshot=scene();UIRuntimeLayoutSystem layout;UITextDrawCache texts;
    std::vector<UiTextVisual> visuals;
    for(const auto& node:snapshot.nodes)if(node.rect) {
        UiTextVisual text;text.game_object_id=node.id;text.data.utf8_text="World cache 123";
        text.data.font_size=18;visuals.push_back(std::move(text));
    }
    auto update=[&](UiVec2 extent,float dpi=1,UiLayoutCollection mode=UiLayoutCollection::WorldOnly) {
        const auto result=layout.update(snapshot,extent,dpi,mode);
        require(result.status==UiLayoutUpdateStatus::Ready,"layout rejected");
        (void)texts.update(layout.entries(),visuals,atlas);return result;
    };
    update({1920,1080});const auto warm=texts.rebuild_count();require(warm==world_count,"World warm count");
    const auto begin=std::chrono::steady_clock::now();std::size_t recalculated=0;
    for(int frame=0;frame<240;++frame)for(int view=0;view<2;++view) {
        const UiVec2 extent=view?UiVec2{800,1200}:UiVec2{1920,1080};
        auto p=glm::perspectiveRH_ZO(glm::radians(60.f),extent.x/extent.y,.1f,100.f);p[1][1]*=-1;
        const auto camera=sentwin::math::prepare_camera_projection({glm::lookAtRH(glm::vec3(frame*.001f,0,8),
            glm::vec3(0),glm::vec3(0,1,0)),p});
        require(bool(camera)&&bool(sentwin::math::world_to_viewport(*camera.value,{0,0,0})),"moving view query");
        recalculated+=update(extent,view?1.5f:1).statistics.recalculated_nodes;
    }
    const auto milliseconds=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
    std::cout<<"World CPU warm loop: controls="<<world_count<<" views=2 frames=240 local_recalculations="<<recalculated
        <<" text_reflows="<<texts.rebuild_count()-warm<<" loop_ms="<<milliseconds<<'\n';
    require(recalculated==0&&texts.rebuild_count()==warm,"dual extent/DPI/camera must not reflow World UI");
    const auto change=[&](auto mutation) {
        const auto before=texts.rebuild_count();mutation();const auto result=update({1280,720});
        std::cout<<"World config invalidation: local_recalculations="<<result.statistics.recalculated_nodes
            <<" text_reflows="<<texts.rebuild_count()-before<<'\n';
        require(result.statistics.recalculated_nodes==0&&texts.rebuild_count()==before,
            "world transform/input/inactive screen settings must not invalidate local text/layout");
    };
    change([&]{snapshot.nodes[0].canvas->world_units_per_ui_unit=.02f;});
    change([&]{snapshot.nodes[0].canvas->world_pivot={.2f,.8f};});
    change([&]{snapshot.nodes[0].canvas->world_pointer_mode=UiWorldPointerMode::ColliderBlocking;});
    change([&]{snapshot.nodes[0].canvas->reference_resolution={640,480};});
    auto count=texts.rebuild_count();visuals[0].data.utf8_text="one changed label";
    require(update({1280,720}).statistics.recalculated_nodes==0&&texts.rebuild_count()==count+1,"one label reflows only itself");
    count=texts.rebuild_count();snapshot.nodes[1].rect->anchored_position.x+=5;
    require(update({1280,720}).statistics.recalculated_nodes==1&&texts.rebuild_count()==count+1,"one leaf layout dirties only itself");
    update({1280,720},1,UiLayoutCollection::IncludeWorld);count=texts.rebuild_count();
    const auto changed=update({1920,1080},1.5f,UiLayoutCollection::IncludeWorld);
    require(changed.statistics.recalculated_nodes==overlay_count+1&&texts.rebuild_count()==count+overlay_count,
        "mixed extent rebuild is Overlay-only");
    count=texts.rebuild_count();const auto generation=layout.layout_generation();
    snapshot.nodes[0].canvas->sort_order=10;
    const auto sorted=update({1920,1080},1.5f,UiLayoutCollection::IncludeWorld);
    require(sorted.statistics.recalculated_nodes==0&&texts.rebuild_count()==count&&sorted.layout_generation>generation,
        "sort changes presentation generation/order without text reflow");
    for(const auto& entry:layout.entries())if(entry.canvas_id==snapshot.nodes[0].id)
        require(entry.canvas_sort_order==10,"current Canvas sorting layer must reach cached entries");
    std::cout<<"World targeted invalidation, Overlay coexistence and sort propagation passed\n";
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
