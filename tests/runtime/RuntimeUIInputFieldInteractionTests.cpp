#include "runtime/ui/RuntimeUIInputFieldSystem.h"
#include "runtime/ui/UITextLayout.h"
#include "core/EditorRuntimeContext.h"
#include "input/PlatformTextInputState.h"
#include "input/ImeUnicode.h"

#include <algorithm>
#include <iostream>
#include <stdexcept>

using namespace sentwin::runtime::ui;
using namespace sentwin::input;
namespace {
void require(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
std::string utf8(std::u8string_view s) { return {reinterpret_cast<const char*>(s.data()),s.size()}; }
struct Clipboard : ITextEditingPlatform {
    TextShortcutModifier modifier=TextShortcutModifier::Control;
    std::string contents;
    bool fail_read=false, fail_write=false;
    unsigned reads=0,writes=0;
    bool ime_enabled=false;
    PlatformTextInputState ime;
    std::optional<TextInputRect> caret;
    void set_text_input_caret(TextInputRect rect) override { caret=rect; }
    bool supports_composition() const noexcept override { return ime_enabled; }
    void set_text_input_session(std::uint64_t token) override {
        if (ime_enabled && ime.session!=token) ime.activate(token);
    }
    std::vector<PlatformTextEvent> take_text_events() override { return ime.take(); }
    bool ime_owns_edit_keys() const noexcept override { return ime.composing || ime.frame_owned; }
    void cancel_composition() override { ime.composing=false; }
    TextShortcutModifier shortcut_modifier() const noexcept override { return modifier; }
    std::optional<std::string> read_clipboard_utf8() override { ++reads; return fail_read ? std::nullopt : std::optional(contents); }
    bool write_clipboard_utf8(std::string_view text) override { ++writes; if(fail_write)return false; contents=text;return true; }
};
std::shared_ptr<RuntimeFontFace> font() {
    sentwin::core::EditorRuntimeContext context; context.font_root=SENTWIN_TEST_FONT_ROOT;
    static auto face=RuntimeFontFace::load(runtime_font_sources(context.runtime_resources()).primary);
    require(bool(face),"fixture font missing"); return face;
}
struct Fixture {
    RuntimeUIInputFieldSystem system;
    InputDeviceState device;
    UIPointerScope scope{"text-interaction-project","scene",1,1,1};
    std::vector<UiInputFieldCandidate> fields;
    std::vector<UIDrawCommand> commands;
    std::vector<UiLayoutEntry> layout;
    std::vector<UiTextEditGeometry> measured;
    std::vector<UiTextGlyphDraw> glyphs;
    RuntimeGlyphAtlas atlas{font(),{},256,4};
    UITextDrawCache cache;
    Clipboard clipboard;
    UiInputFieldFrameResult last;
    double now=0;
    Fixture(std::string initial="Wi",float width=600) {
        device.set_window_focused(true);
        add("first",std::move(initial),{{0,0},{width,48}},0);
        tick();
    }
    void add(const char* id,std::string initial,UiCalculatedRect rect,std::uint64_t paint) {
        UiInputFieldCandidate field{GameObjectId(id),paint+1,{}};
        field.data.initial_text=std::move(initial);field.data.max_graphemes=512;
        fields.push_back(field);
        UIDrawCommand command;command.game_object_id=field.id;command.canvas_id=GameObjectId("canvas");
        command.screen_rect=rect;command.clip_rect=rect;command.paint_order=paint;
        commands.push_back(command);
        UiLayoutEntry entry;entry.game_object_id=field.id;entry.canvas_id=command.canvas_id;
        entry.screen_rect=rect;entry.clip_rect=rect;entry.paint_order=paint;entry.layout_generation=1;
        layout.push_back(entry);
    }
    const UiInputFieldPresentation& state(const char* id="first") const {
        for(const auto& p:last.presentation)if(p.id==GameObjectId(id))return p;
        throw std::runtime_error("missing presentation");
    }
    std::string text()const {return state().placeholder?"":state().display_text;}
    const UiTextEditGeometry& geometry(const char* id="first")const {
        for(const auto& g:measured)if(g.id==GameObjectId(id))return g;
        throw std::runtime_error("missing measured text");
    }
    void render() {
        std::vector<UiTextVisual> visuals;
        for(const auto& state:last.presentation) {
            const auto it=std::ranges::find_if(fields,[&](const auto& f){return f.id==state.id;});
            UiTextVisual v;v.game_object_id=state.id;v.data.utf8_text=state.display_text;
            v.data.font_size=it->data.font_size;v.data.wrap=false;v.data.vertical_align=UiTextVerticalAlign::Middle;
            v.padding=it->data.padding;v.input_component_identity=it->component_identity;v.text_revision=state.text_revision;
            v.placeholder=state.placeholder;v.scroll_x=state.scroll_x;v.control_order=2;
            v.password_control=it->data.password;v.password_revealed=state.password_revealed;v.sensitive_text=state.visible_password;
            if(state.composing)v.composition_range={{state.composition_begin,state.composition_end}};
            if(state.focused){v.caret_codepoints=state.caret_codepoints;v.anchor_codepoints=state.anchor_codepoints;}
            visuals.push_back(std::move(v));
        }
        measured.clear();
        glyphs=cache.update(layout,visuals,atlas,{},&measured);
    }
    UiInputFieldFrameResult tick(std::initializer_list<SenTwinKey> keys={},std::string text={},bool mouse=false,
        UiVec2 point={20,20},double seconds=0) {
        device.begin_frame();
        for(std::size_t i=1;i<sentwin_key_count();++i)device.set_key(static_cast<SenTwinKey>(i),false);
        for(const auto key:keys)device.set_key(key,true);
        device.set_mouse_button(SenTwinMouseButton::Left,mouse);
        device.set_mouse_game_view_position({point.x,point.y});device.append_text_utf8(std::move(text));now+=seconds;
        RoutedInputFrame routed;routed.runtime=device;routed.runtime_allowed=true;routed.ui_pointer_allowed=true;
        routed.source_frame_sequence=device.frame_sequence();routed.input_generation=scope.input_generation;routed.play_session_generation=1;
        last=system.evaluate(scope,fields,commands,{1200,800},routed,measured,&clipboard,now);
        clipboard.ime.begin_frame();
        render();return last;
    }
    UiInputFieldFrameResult key(std::initializer_list<SenTwinKey> keys) {auto result=tick(keys);tick();return result;}
    UiVec2 point(std::size_t scalar)const {
        const auto& g=geometry();
        return g.transform.apply({g.content_rect.min.x+g.caret_stops.at(scalar)-g.scroll_x,g.content_rect.min.y+10});
    }
    void click(std::size_t scalar) {const auto p=point(scalar);tick({},"",true,p);tick({},"",false,p);}
};

void mouse_and_selection() {
    Fixture f(utf8(u8"Wi中é😀"));
    const auto g=f.geometry();
    require(g.caret_stops[1]>g.caret_stops[2]-g.caret_stops[1],"proportional font fixture must distinguish W/i");
    f.click(1);require(f.state().caret_codepoints==1,"click uses actual proportional advances");
    auto a=f.point(1), b=f.point(3);
    f.tick({},"",true,a);f.tick({},"",true,b);f.tick({},"",false,b);
    require(f.state().anchor_codepoints==1&&f.state().caret_codepoints==3,"drag extends selection");
    require(std::ranges::any_of(f.glyphs,[](const auto& g){return g.solid&&g.control_order==1&&g.screen_rect.size.x>1;}),"selection rectangle rendered below text");
    f.key({SenTwinKey::LeftControl,SenTwinKey::C});require(f.clipboard.contents==utf8(u8"i中"),"copy selection");
    f.key({SenTwinKey::LeftShift,SenTwinKey::Right});
    require(f.state().caret_codepoints==5&&f.state().anchor_codepoints==1,"Shift right crosses whole combining grapheme");
    f.key({SenTwinKey::LeftControl,SenTwinKey::C});require(f.clipboard.contents==utf8(u8"i中é"),"combining selection remains intact");
    f.key({SenTwinKey::Home});require(f.state().caret_codepoints==0&&f.state().anchor_codepoints==0,"Home collapses selection");
    f.key({SenTwinKey::LeftShift,SenTwinKey::End});
    f.key({SenTwinKey::LeftControl,SenTwinKey::C});require(f.clipboard.contents==utf8(u8"Wi中é😀"),"Shift End Unicode selection");
    // Geometry and input are in Game target pixels, including rotation; no desktop DPI estimate.
    Fixture rotated("Wide");
    for(auto& c:rotated.commands) {
        c.screen_rect.min={200,150};c.transform=ui_rotation(37,{200,150});
        const auto corners=ui_corners(c.screen_rect,c.transform);c.clip_polygon.assign(corners.begin(),corners.end());
        c.clip_rect=ui_polygon_bounds(corners);
    }
    for(auto& l:rotated.layout) {
        l.screen_rect=rotated.commands[0].screen_rect;l.transform=rotated.commands[0].transform;
        l.clip_polygon=rotated.commands[0].clip_polygon;l.clip_rect=rotated.commands[0].clip_rect;
        ++l.layout_generation;
    }
    rotated.render();rotated.click(2);
    require(rotated.state().caret_codepoints==2,"rotated click uses inverse actual layout transform");
}
void clipboard_and_cancel() {
    Fixture f("baseline");f.click(8);
    f.key({SenTwinKey::LeftControl,SenTwinKey::A});
    f.clipboard.fail_write=true;
    require(f.key({SenTwinKey::LeftControl,SenTwinKey::X}).clipboard_failed&&f.text()=="baseline","failed clipboard write must not cut");
    f.clipboard.fail_write=false;
    f.key({SenTwinKey::LeftControl,SenTwinKey::X});require(f.text().empty()&&f.clipboard.contents=="baseline","cut through platform interface");
    f.clipboard.contents=utf8(u8"中\r\nA😀B");f.fields[0].data.max_graphemes=3;
    f.key({SenTwinKey::LeftControl,SenTwinKey::V});require(f.text()==utf8(u8"中A😀"),"paste uses shared single-line and grapheme limit rules");
    f.clipboard.contents="\xc0\xaf";
    f.key({SenTwinKey::LeftControl,SenTwinKey::V});require(f.text()==utf8(u8"中A😀"),"invalid UTF-8 clipboard rejected atomically");
    f.fields[0].data.read_only=true;f.tick();const auto reads=f.clipboard.reads;
    f.key({SenTwinKey::LeftControl,SenTwinKey::V});require(f.clipboard.reads==reads,"readonly paste cannot read/write");
    f.fields[0].data.read_only=false;f.tick();
    Fixture cancel("baseline");cancel.click(8);cancel.tick({}," changed");
    const auto cancelled=cancel.key({SenTwinKey::Escape});
    require(cancel.text()=="baseline"&&!cancel.system.focused().valid()&&cancelled.events.size()==3&&
        cancelled.events[0].type==UiInputFieldEventType::ValueChanged&&cancelled.events[1].type==UiInputFieldEventType::Cancel&&
        cancelled.events[2].type==UiInputFieldEventType::EndEdit,"Escape restores value then emits Changed/Cancel/EndEdit");
    cancel.click(8);cancel.tick({}," committed");
    const auto submitted=cancel.tick({SenTwinKey::Enter});
    require(submitted.events.size()==2&&submitted.events[0].type==UiInputFieldEventType::Submit&&
        cancel.text()=="baseline committed"&&!cancel.system.focused().valid(),"Enter emits Submit and preserves value");
    require(cancel.tick({SenTwinKey::Enter}).events.empty(),"held Enter must not submit twice");
    Fixture password;
    password.fields[0].data.password=true;password.fields[0].data.initial_text.clear();password.tick();password.click(0);
    password.tick({},utf8(u8"密😀"));password.key({SenTwinKey::LeftControl,SenTwinKey::A});
    const auto writes=password.clipboard.writes;
    password.key({SenTwinKey::LeftControl,SenTwinKey::C});password.key({SenTwinKey::LeftControl,SenTwinKey::X});
    require(password.clipboard.writes==writes&&password.text()=="**","password never copied/cut");
    password.key({SenTwinKey::Escape});require(password.text().empty(),"password Escape clears without plaintext baseline copy");
    Fixture command("mac");command.clipboard.modifier=TextShortcutModifier::Super;command.click(3);
    command.key({SenTwinKey::LeftSuper,SenTwinKey::A});command.key({SenTwinKey::LeftSuper,SenTwinKey::C});
    require(command.clipboard.contents=="mac","primary shortcut modifier comes from platform abstraction");
    command.key({SenTwinKey::LeftSuper,SenTwinKey::Z});require(command.text()=="mac","unsupported internal Undo cannot mutate value");
}
void navigation_repeat_and_lifetime() {
    Fixture f;f.add("hidden","",{{0,70},{200,48}},1);f.add("last","",{{0,140},{200,48}},2);
    f.fields[1].data.interactable=false;std::reverse(f.fields.begin(),f.fields.end());f.tick();
    f.key({SenTwinKey::Tab});require(f.system.focused()==GameObjectId("first"),"Tab order is deterministic, not candidate order");
    f.key({SenTwinKey::Tab});require(f.system.focused()==GameObjectId("last"),"Tab skips noninteractable");
    f.key({SenTwinKey::LeftShift,SenTwinKey::Tab});require(f.system.focused()==GameObjectId("first"),"reverse navigation");
    f.key({SenTwinKey::LeftShift,SenTwinKey::Tab});require(f.system.focused()==GameObjectId("last"),"navigation wraps");
    const auto repeat=[](unsigned fps){
        Fixture r(std::string(100,'W'),80);r.key({SenTwinKey::Tab});r.key({SenTwinKey::Home});
        r.tick({SenTwinKey::Right});
        for(unsigned frame=0;frame<fps;++frame)r.tick({SenTwinKey::Right},"",false,{20,20},1.0/fps);
        require(r.geometry().scroll_x>0,"horizontal scrolling follows caret");
        const auto caret=std::ranges::find_if(r.glyphs,[](const auto& g){return g.solid&&g.control_order==3;});
        require(caret!=r.glyphs.end()&&caret->screen_rect.min.x>=r.geometry().content_rect.min.x&&
            caret->screen_rect.min.x+1<=r.geometry().content_rect.min.x+r.geometry().content_rect.size.x,"caret stays in content viewport");
        return r.state().caret_codepoints;
    };
    require(repeat(30)==15&&repeat(120)==15,"repeat uses time deadlines, not per-frame Held count");
    for(unsigned fps:{30u,120u}) {
        Fixture erase(std::string(100,'x'),80);erase.key({SenTwinKey::Tab});erase.tick({SenTwinKey::Backspace});
        for(unsigned frame=0;frame<fps;++frame)erase.tick({SenTwinKey::Backspace},"",false,{20,20},1.0/fps);
        require(erase.text().size()==85,"held Backspace repeats at the same rate at different FPS");
    }
    Fixture deleted("abc");deleted.click(1);auto p=deleted.point(2);deleted.tick({},"",true,p);
    deleted.fields.clear();deleted.commands.clear();deleted.tick({},"",true,p);
    require(!deleted.system.focused().valid()&&!deleted.last.consume_left,"deletion clears focus and drag capture");
    Fixture resize("abc");resize.click(1);p=resize.point(1);resize.tick({},"",true,p);
    resize.commands[0].screen_rect.size.x+=20;resize.commands[0].clip_rect=resize.commands[0].screen_rect;
    resize.layout[0].screen_rect=resize.commands[0].screen_rect;resize.layout[0].clip_rect=resize.commands[0].clip_rect;
    ++resize.layout[0].layout_generation;resize.render();resize.tick({},"",true,p);
    require(!resize.last.consume_left,"re-layout cancels drag ownership instead of applying old pointer space");
    Fixture stale("Wi");const auto old=stale.geometry();stale.fields[0].data.font_size=32;
    stale.measured={old};stale.tick({},"",true,{20,20});
    require(stale.state().caret_codepoints==2,"stale font/config geometry must not estimate pointer index");
}
void ime_state_and_coordinates() {
    const auto decoded=decode_ime_utf16(u"中😀é",2);
    require(decoded&&decoded->utf8==utf8(u8"中😀é")&&decoded->cursor==1,"UTF16 cursor inside surrogate snaps back");
    require(decode_ime_utf16(u"中😀é",3)->cursor==2,"UTF16 cursor counts scalars, not bytes");
    require(!decode_ime_utf16(std::u16string(1,char16_t(0xd800)),0),"invalid surrogate rejected");
    const auto client=text_caret_to_client({100,40,2,20},{{200,80,800,450},1600,900});
    require(client&&client->x==250&&client->y==100&&client->width==1&&client->height==10,"fitted target pixels to client, no double DPI scale");
    require(!text_caret_to_client({},{}),"zero/minimized viewport rejected");
    PlatformTextInputState queue;queue.activate(11);queue.publish(PlatformTextEventKind::Update,"old");
    queue.activate(12);require(queue.take().empty()&&!queue.composing,"focus revoke drops old text");
    for(int i=0;i<260;++i)queue.publish(PlatformTextEventKind::Update,"x");
    const auto overflow=queue.take();require(overflow.size()==1&&overflow[0].kind==PlatformTextEventKind::Cancel,"overflow atomically cancels, no partial tail");

    Fixture f("base");f.clipboard.ime_enabled=true;f.click(4);
    f.clipboard.ime.publish(PlatformTextEventKind::Start);
    f.clipboard.ime.publish(PlatformTextEventKind::Update,"ni",1);
    f.tick({SenTwinKey::Enter});
    require(f.system.focused().valid()&&f.text()=="baseni"&&f.state().composing,"preedit shown without Enter submission");
    auto paused=f.state();paused.blur();
    require(!paused.focused&&!paused.composing&&paused.display_text=="base","Pause snapshot removes preedit without losing committed value");
    require(std::ranges::any_of(f.glyphs,[](const auto& g){return g.solid&&g.screen_rect.size.y==1&&g.screen_rect.size.x>1;}),"composition underline uses actual layout");
    f.tick({SenTwinKey::Left});require(f.state().caret_codepoints==5,"IME owns physical navigation keys");
    f.tick();
    require(f.clipboard.caret&&f.clipboard.caret->y==f.geometry().caret_rect.min.y,"candidate uses actual vertical text alignment");
    f.clipboard.ime.publish(PlatformTextEventKind::Cancel);f.tick({SenTwinKey::Escape});
    require(f.text()=="base"&&f.system.focused().valid(),"IME cancel preserves committed baseline and consumes Escape");
    f.clipboard.ime.publish(PlatformTextEventKind::Start);
    f.clipboard.ime.publish(PlatformTextEventKind::Update,"zhong",5);f.tick();
    f.clipboard.ime.publish(PlatformTextEventKind::Commit,utf8(u8"中"));
    f.clipboard.ime.publish(PlatformTextEventKind::Cancel);
    f.tick({SenTwinKey::Enter});
    require(f.text()==utf8(u8"base中")&&f.system.focused().valid()&&!f.state().composing,"result inserts once, confirming Enter not Submit");
    f.tick();f.key({SenTwinKey::Enter});require(!f.system.focused().valid(),"next independent Enter submits");
    f.click(0);const auto token=f.clipboard.ime.session;
    f.clipboard.ime.publish(PlatformTextEventKind::Update,"old",3);f.scope.scene_generation++;
    f.tick();require(!f.system.focused().valid()&&f.clipboard.ime.session==0&&f.text()=="base","Scene change rejects old session result");
    f.click(0);require(f.clipboard.ime.session!=token,"new focus never reuses old text token");
    f.clipboard.ime.publish(PlatformTextEventKind::Update,"pending",7);f.tick();
    f.fields.clear();f.commands.clear();f.tick({SenTwinKey::Enter});
    require(f.clipboard.ime.session==0&&f.last.consume_keyboard,"deletion ends ownership but cannot leak old IME confirmation to gameplay");
    Fixture minimized("a");minimized.clipboard.ime_enabled=true;minimized.click(1);
    const auto old=minimized.clipboard.ime.session;
    minimized.clipboard.ime.activate(0);minimized.clipboard.ime.focus_lost(old);minimized.tick();
    require(!minimized.system.focused().valid()&&minimized.clipboard.ime.session==0,"native minimize revocation cannot silently restart focus");
    Fixture password;password.clipboard.ime_enabled=true;password.fields[0].data.password=true;
    password.fields[0].data.initial_text.clear();password.tick();password.click(0);
    password.clipboard.ime.publish(PlatformTextEventKind::Update,utf8(u8"密😀"),2);password.tick();
    require(password.text()=="**"&&password.state().composing,"preedit password never leaks to presentation");
}
void password_policy_tests() {
    Fixture f;f.fields[0].data.password=true;f.fields[0].data.initial_text.clear();f.tick();f.click(0);
    const auto secret=utf8(u8"W中é😀");f.tick({},secret);
    require(f.text()=="****"&&!f.state().visible_password,"default diagnostic snapshot contains masks only");
    f.click(2);f.key({SenTwinKey::LeftShift,SenTwinKey::Right});
    const auto toggle=[&]{const auto r=password_toggle_rect(f.commands[0].screen_rect);
        UiVec2 p{r.min.x+r.size.x*.5f,r.min.y+10};f.tick({},"",true,p);f.tick({},"",false,p);};
    toggle();
    require(f.state().password_revealed&&f.state().visible_password&&f.state().visible_password->render_utf8()==secret,"explicit render exposure shows unchanged password");
    require(f.text()=="****"&&f.state().anchor_codepoints==2&&f.state().caret_codepoints==4,"reveal maps grapheme selection to real scalar indices");
    const auto writes=f.clipboard.writes;f.key({SenTwinKey::LeftControl,SenTwinKey::C});f.key({SenTwinKey::LeftControl,SenTwinKey::X});
    require(f.clipboard.writes==writes&&f.state().visible_password->render_utf8()==secret,"copy/cut forbidden even while revealed");
    std::weak_ptr<const SensitiveTextDisplay> released=f.state().visible_password;
    toggle();require(!f.state().visible_password&&released.expired()&&f.state().anchor_codepoints==2&&f.state().caret_codepoints==3,"hide preserves grapheme selection and releases render payload");
    f.key({SenTwinKey::LeftControl,SenTwinKey::A});f.clipboard.contents=secret;
    f.fields[0].data.allow_password_paste=false;f.tick();const auto reads=f.clipboard.reads;
    f.key({SenTwinKey::LeftControl,SenTwinKey::V});require(f.clipboard.reads==reads&&f.text()=="****","disabled paste never accesses clipboard");
    f.fields[0].data.allow_password_paste=true;f.fields[0].data.max_graphemes=3;f.tick();
    f.key({SenTwinKey::LeftControl,SenTwinKey::A});f.clipboard.contents=utf8(u8"中\r\né😀extra");f.key({SenTwinKey::LeftControl,SenTwinKey::V});
    require(f.text()=="***","password paste uses single-line and grapheme limit");
    f.click(1);require(f.state().caret_codepoints==1,"mask click index uses real grapheme boundaries");
    toggle();f.click(2);require(f.state().caret_codepoints==3,"revealed proportional/combining click does not split grapheme");
    toggle();const auto submit=f.key({SenTwinKey::Enter});
    require(!submit.events.empty()&&submit.events[0].type==UiInputFieldEventType::Submit&&f.text()=="***","submission retains value without text in event payload");
    f.click(0);toggle();released=f.state().visible_password;
    f.commands.clear();f.tick();require(f.text().empty()&&!f.state().visible_password&&released.expired(),"closed page releases sensitive value and display handle");
    f.commands.push_back({});f.commands.back().game_object_id=GameObjectId("first");
    f.commands.back().screen_rect={{0,0},{600,48}};f.commands.back().clip_rect=f.commands.back().screen_rect;
    f.tick();require(f.text().empty()&&!f.state().password_revealed,"reopened page does not recover password");
    f.system.reset();f.tick();require(f.text().empty(),"Stop/reset drops password state");
}
void script_text_gateway_tests() {
    Fixture f;const auto id=f.fields[0].id;const auto instance=f.fields[0].component_identity;
    RuntimeUIInputFieldSystem early;early.ensure_field(id,instance,f.fields[0].data);
    require(early.set_runtime_text(id,instance,"from-awake",false),"Awake can prepare the single existing text model");
    RoutedInputFrame first;first.runtime=f.device;first.runtime_allowed=true;first.ui_pointer_allowed=true;
    first.input_generation=1;first.play_session_generation=1;first.source_frame_sequence=f.device.frame_sequence();
    const auto initial=early.evaluate(f.scope,f.fields,f.commands,{1200,800},first);
    require(initial.presentation[0].display_text=="from-awake","first input frame preserves a safely queued Awake value");
    require(f.system.set_runtime_text(id,instance,"program",true),"program set accepted");
    auto result=f.tick();
    require(std::ranges::count_if(result.events,[](const auto& e){return e.type==UiInputFieldEventType::ValueChanged;})==1,"one program change notification");
    require(f.system.set_runtime_text(id,instance,"program",true),"same value accepted");
    require(f.tick().events.empty(),"same value does not notify twice");
    require(f.system.set_runtime_text(id,instance,"silent",false)&&f.tick().events.empty()&&f.system.read_text(id,instance)=="silent","silent set has no notification");
    require(!f.system.set_runtime_text(id,instance+1,"old",true)&&!f.system.read_text(id,instance+1),"stale component cannot read/write");
    f.system.request_focus(id,instance);f.tick();require(f.system.focused()==id,"script focus applied during input phase");
    f.clipboard.ime_enabled=true;f.tick();f.clipboard.ime.publish(PlatformTextEventKind::Update,"pending",3);
    result=f.tick();require(result.events.empty(),"IME composition is not a committed change event");
    f.system.reset();require(!f.system.read_text(id,instance),"Stop removes explicit runtime text reads");
}
}
int run_input_field_interaction_tests() {
    try { mouse_and_selection();clipboard_and_cancel();navigation_repeat_and_lifetime();ime_state_and_coordinates();password_policy_tests();script_text_gateway_tests();
        std::cout<<"InputField interaction/font/clipboard/repeat tests passed\n";return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
