#include "runtime/ui/UIWorldPointer.h"
#include "runtime/ui/RuntimeUIInputFieldSystem.h"
#include "runtime/ui/UITextLayout.h"
#include "input/PlatformTextInputState.h"
#include <glm/gtc/matrix_transform.hpp>
#include <glm/ext/matrix_clip_space.hpp>
#include <algorithm>
#include <iostream>
#include <stdexcept>
using namespace sentwin::runtime::ui;
using namespace sentwin::input;
namespace {
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
struct Platform:ITextEditingPlatform {
    TextInputRect caret;std::uint64_t session=0;unsigned caret_updates=0;
    PlatformTextInputState ime;
    TextInputViewport viewport{{200,80,400,300},800,600};
    std::optional<TextInputRect> client_caret;
    TextShortcutModifier shortcut_modifier()const noexcept override{return TextShortcutModifier::Control;}
    std::optional<std::string> read_clipboard_utf8()override{return "paste";}
    bool write_clipboard_utf8(std::string_view)override{return true;}
    bool supports_composition()const noexcept override{return true;}
    bool ime_owns_edit_keys()const noexcept override{return ime.composing||ime.frame_owned;}
    std::vector<PlatformTextEvent> take_text_events()override{return ime.take();}
    void cancel_composition()override{ime.composing=false;}
    void set_text_input_session(std::uint64_t token)override{if(session!=token)ime.activate(token);session=token;}
    void set_text_input_caret(TextInputRect value)override{caret=value;client_caret=text_caret_to_client(value,viewport);++caret_updates;}
};
}
int run_world_input_field_tests()try {
    const UIPointerScope scope{"project","scene",1,1,1,1};
    UiPointerCanvas canvas;canvas.id=GameObjectId("world");canvas.config.render_mode=UiCanvasRenderMode::WorldSpace;
    canvas.config.world_size={800,600};canvas.config.world_pointer_mode=UiWorldPointerMode::ColliderBlocking;
    const UiScope geometry_scope{"project",{"scene"},sentwin::runtime::AuthoringScopeGeneration{1},
        sentwin::runtime::PlaySessionGeneration{1},sentwin::runtime::RuntimeEpoch{1}};
    auto world=glm::translate(glm::mat4(1),{.4f,.2f,0})*
        glm::rotate(glm::mat4(1),.3f,glm::vec3(0,1,0))*glm::scale(glm::mat4(1),{1.2f,.8f,1});
    const auto geometry=build_world_canvas_geometry(canvas.config,world,geometry_scope,canvas.id,1,1,1,true);
    check(bool(geometry),"field Canvas geometry");canvas.geometry=geometry.value;
    UiInputFieldCandidate field{GameObjectId("field"),42,{}};field.data.initial_text="ABCDE";
    UIDrawCommand command;command.game_object_id=field.id;command.canvas_id=canvas.id;
    command.target_identity=42;command.input_field_surface=true;command.screen_rect={{200,260},{300,50}};
    command.transform=ui_rotation(17,{350,285});const auto corners=ui_corners(command.screen_rect,command.transform);
    command.clip_polygon.assign(corners.begin(),corners.end());command.clip_rect=ui_polygon_bounds(corners);canvas.commands={command};
    UiLayoutEntry entry;entry.game_object_id=field.id;entry.canvas_id=canvas.id;entry.screen_rect=command.screen_rect;
    entry.clip_rect=command.clip_rect;entry.transform=command.transform;entry.clip_polygon=command.clip_polygon;
    entry.render_mode=UiCanvasRenderMode::WorldSpace;entry.layout_generation=1;
    const auto view=glm::lookAtRH(glm::vec3(0,0,8),glm::vec3(0),glm::vec3(0,1,0));
    auto p=glm::perspectiveRH_ZO(glm::radians(60.f),4.f/3,.1f,100.f);p[1][1]*=-1;
    auto projection=sentwin::math::prepare_camera_projection({view,p});check(bool(projection),"field camera");
    const auto font=RuntimeFontFace::load(std::filesystem::path(SENTWIN_TEST_FONT_ROOT)/"Inter-Regular.otf");check(bool(font),"field actual font");
    RuntimeGlyphAtlas atlas(font,nullptr);RuntimeUIInputFieldSystem system;InputDeviceState device;Platform platform;
    UiPointerProjectionFrame projected;UiInputFieldFrameResult result;std::vector<UiTextEditGeometry> measured;
    double seconds=0;
    auto measure=[&] {
        if(result.presentation.empty())return;
        const auto& state=result.presentation.front();UiTextVisual text;text.game_object_id=field.id;
        text.data.utf8_text=state.display_text;text.data.font_size=24;text.padding=field.data.padding;
        text.input_component_identity=42;text.text_revision=state.text_revision;
        text.placeholder=state.placeholder;
        if(state.composing)text.composition_range={{state.composition_begin,state.composition_end}};
        text.caret_codepoints=state.caret_codepoints;text.anchor_codepoints=state.anchor_codepoints;
        text.scroll_x=state.scroll_x;measured.clear();
        const std::array entries{entry};const std::array texts{text};
        (void)build_ui_text_glyphs(entries,texts,atlas,{},&measured);
    };
    auto tick=[&](bool down,UiVec2 pointer,std::initializer_list<SenTwinKey> keys=std::initializer_list<SenTwinKey>{},std::string committed=std::string{}) {
        device.begin_frame();device.set_window_focused(true);device.set_mouse_button(SenTwinMouseButton::Left,down);
        for(const auto key:{SenTwinKey::W,SenTwinKey::Enter,SenTwinKey::Escape,SenTwinKey::Tab,SenTwinKey::Left,SenTwinKey::LeftShift})
            device.set_key(key,std::ranges::find(keys,key)!=keys.end());
        if(!committed.empty())device.append_text_utf8(std::move(committed));
        device.set_mouse_game_view_position({pointer.x,pointer.y});RoutedInputFrame frame;
        frame.runtime=device;frame.runtime_allowed=frame.ui_pointer_allowed=true;frame.input_generation=1;
        frame.play_session_generation=1;frame.source_frame_sequence=device.frame_sequence();
        projected.prepare(scope,std::span(&canvas,1),{800,600},pointer,&*projection.value);projected.resolve({true,{}});
        result=system.evaluate(scope,std::span(&field,1),canvas.commands,{800,600},frame,measured,&platform,seconds+=.016,&projected);
        measure();
        platform.ime.begin_frame();
    };
    tick(false,{0,0});system.request_focus(field.id,42);tick(false,{0,0});check(system.focused()==field.id,"World program focus");
    check(!measured.empty()&&measured.front().caret_stops.size()>=3,"real measured caret stops");
    const auto& g=measured.front();const auto point=g.transform.apply({g.content_rect.min.x+g.caret_stops[2],g.content_rect.min.y+10});
    const auto position=canvas.geometry->canvas_local_to_world*glm::vec4(point.x,point.y,0,1);
    const auto screen=sentwin::math::world_to_screen(*projection.value,{{0,0},{800,600}},glm::vec3(position));check(bool(screen),"field projection");
    const UiVec2 mouse{screen.value->point.pixels.x,screen.value->point.pixels.y};
    tick(true,mouse);check(result.presentation.front().caret_codepoints==2,"click uses local proportional-font metrics");
    tick(false,mouse);tick(false,mouse);
    const auto caret=projected.project_rect(field.id,measured.front().caret_rect,measured.front().transform);
    check(caret&&platform.session&&platform.caret_updates&&std::abs(platform.caret.x-caret->min.x)<.1f&&
        std::abs(platform.caret.y-caret->min.y)<.1f,"World IME caret projects to actual output pixels");
    tick(true,mouse);tick(true,{5,300});check(result.consume_left,"drag out keeps text capture");tick(false,{5,300});
    check(result.presentation.front().anchor_codepoints!=result.presentation.front().caret_codepoints,"World drag selects without fixed character widths");
    // Fresh projection every frame, including during a text_revision change.
    tick(false,mouse);system.set_runtime_text(field.id,42,"ABCDE",false);tick(false,mouse);tick(false,mouse);
    const auto old_caret=platform.caret;
    platform.ime.publish(PlatformTextEventKind::Update,"ni",2);
    const auto camera_view=glm::lookAtRH(glm::vec3(.6f,.1f,8),glm::vec3(.6f,.1f,0),glm::vec3(0,1,0));
    projection=sentwin::math::prepare_camera_projection({camera_view,p});check(bool(projection),"moved camera");
    const auto insertion=measured.front();
    tick(false,mouse,{SenTwinKey::Enter,SenTwinKey::Left});
    const auto moved=projected.project_rect(field.id,insertion.caret_rect,insertion.transform);
    check(system.focused()==field.id&&result.presentation.front().composing&&result.events.empty(),"IME Enter/navigation is not business Submit");
    check(moved&&std::abs(platform.caret.x-moved->min.x)<.1f&&std::abs(platform.caret.x-old_caret.x)>1,
        "composition revision still reprojects insertion point with moving camera");
    check(platform.client_caret&&std::abs(platform.client_caret->x-(200+platform.caret.x*.5f))<.1f&&
        std::abs(platform.client_caret->y-(80+platform.caret.y*.5f))<.1f,"Game offset/DPI conversion occurs once");
    platform.ime.publish(PlatformTextEventKind::Cancel);tick(false,mouse);tick(false,mouse);
    world[3].x+=.3f;
    const auto moved_geometry=build_world_canvas_geometry(canvas.config,world,geometry_scope,canvas.id,1,2,1,true);
    check(bool(moved_geometry),"moved Canvas");canvas.geometry=moved_geometry.value;
    const auto before_move=platform.caret;tick(false,mouse);
    check(std::abs(platform.caret.x-before_move.x)>1,"Canvas movement updates candidate position without relayout");
    platform.viewport={{0,0,400,300},800,600};tick(false,mouse);
    check(platform.client_caret&&std::abs(platform.client_caret->x-platform.caret.x*.5f)<.1f,"Player client origin and framebuffer scale");
    // The field is still partially visible but the insertion point is clipped.
    // End focus before accepting either a queued IME commit or physical editing.
    const auto baseline=system.read_text(field.id,42);
    const auto insertion_x=measured.front().caret_rect.min.x;
    const auto clipped=ui_corners({{insertion_x+8,250},{250,80}},command.transform);
    canvas.commands[0].clip_polygon.assign(clipped.begin(),clipped.end());
    platform.ime.publish(PlatformTextEventKind::Commit,"must-not-commit");
    tick(false,mouse,{SenTwinKey::W},"must-not-insert");
    check(!system.focused().valid()&&!platform.session&&system.read_text(field.id,42)==baseline&&result.events.empty()&&result.consume_keyboard,
        "clipped insertion cancels focus and rejects queued/physical text without Submit");
    canvas.commands[0].clip_polygon=command.clip_polygon;tick(false,mouse);
    system.request_focus(field.id,42);tick(false,mouse);tick(false,mouse);
    const auto away=glm::lookAtRH(glm::vec3(0,0,8),glm::vec3(0,0,16),glm::vec3(0,1,0));
    projection=sentwin::math::prepare_camera_projection({away,p});tick(false,mouse);
    check(!system.focused().valid()&&!platform.session,"camera-behind field releases focus/session");
    projection=sentwin::math::prepare_camera_projection({view,p});tick(false,mouse);
    system.request_focus(field.id,42);tick(false,mouse);tick(false,mouse);
    canvas.config.enabled=false;canvas.geometry->visible=false;tick(false,mouse);
    check(!system.focused().valid()&&!platform.session,"disabled World releases unique focus and text session");
    std::cout<<"World InputField mapping/focus/caret tests passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
