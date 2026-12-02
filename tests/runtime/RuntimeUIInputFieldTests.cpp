#include "runtime/ui/RuntimeUIInputFieldSystem.h"
#include "scene/UIInputFieldSerialization.h"
#include "input/InputActionRuntime.h"

#include <iostream>
#include <limits>

using namespace sentwin::runtime::ui;
using namespace sentwin::input;
namespace {
int failures = 0;
void check(bool value, const char* why) { if (!value) { ++failures; std::cerr << why << '\n'; } }
std::string utf8(std::u8string_view value) { return {reinterpret_cast<const char*>(value.data()),value.size()}; }
UIDrawCommand rect(const GameObjectId& id, float x) {
    UIDrawCommand command;
    command.game_object_id = id; command.canvas_id = GameObjectId("canvas");
    command.screen_rect = {{x,0},{100,40}}; command.clip_rect=command.screen_rect;
    return command;
}
}

int run_input_field_interaction_tests();
int run_world_input_field_tests();
int main() {
    UIInputFieldComponent component;
    UiInputFieldData config;
    check(component.set_data(config),"default config");
    config.password=true; config.initial_text="secret";
    check(!component.set_data(config),"password defaults must not persist");
    config.initial_text.clear(); check(component.set_data(config),"empty password default");
    auto json=sentwin::scene::input_field_to_json(config);
    check(json["initial_text"]=="" && sentwin::scene::input_field_from_json(json)==config,"config JSON round trip");
    config.allow_password_paste=false;
    auto policy=sentwin::scene::input_field_to_json(config);
    check(policy["data_version"]==2&&!sentwin::scene::input_field_from_json(policy).allow_password_paste,"version 2 persists paste policy only");
    policy["data_version"]=1;policy.erase("allow_password_paste");
    check(sentwin::scene::input_field_from_json(policy).allow_password_paste,"legacy version 1 allows paste without identity migration");
    json["initial_text"]="forbidden";
    bool rejected=false; try { (void)sentwin::scene::input_field_from_json(json); } catch(...) { rejected=true; }
    check(rejected,"reject plaintext password on read");
    config.password=false; config.padding=std::numeric_limits<float>::quiet_NaN();
    check(!component.set_data(config),"nonfinite geometry rejected");
    config.padding=6; config.max_graphemes=65537;
    check(!component.set_data(config),"length cap validation");
    auto clone=component.clone();
    check(static_cast<UIInputFieldComponent*>(clone.get())->instance_identity()!=component.instance_identity(),"clone has fresh runtime identity");

    UiInputFieldCandidate field{GameObjectId("field"),1,{}};
    field.data.max_graphemes=3;
    std::vector<UiInputFieldCandidate> fields{field};
    std::vector<UIDrawCommand> commands{rect(field.id,0)};
    UIPointerScope scope{"project","scene",1,1,1};
    InputDeviceState device; device.set_window_focused(true);
    RuntimeUIInputFieldSystem system;
    const auto frame=[&](bool click,std::string text={},SenTwinKey key=SenTwinKey::Unknown, float x=20.f) {
        device.begin_frame();
        for (auto k:{SenTwinKey::Backspace,SenTwinKey::Delete,SenTwinKey::Left,SenTwinKey::Home,SenTwinKey::Enter}) device.set_key(k,false);
        if(key!=SenTwinKey::Unknown)device.set_key(key,true);
        device.set_mouse_button(SenTwinMouseButton::Left,click); device.set_mouse_game_view_position({x,20});
        device.append_text_utf8(std::move(text));
        RoutedInputFrame result;
        result.runtime=device; result.runtime_allowed=true; result.ui_pointer_allowed=true;
        result.source_frame_sequence=device.frame_sequence(); result.input_generation=scope.input_generation;
        result.play_session_generation=scope.play_session_generation;
        return result;
    };
    auto input=frame(false);
    auto result=system.evaluate(scope,fields,commands,{300,200},input);
    check(!system.focused().valid() && result.presentation[0].placeholder,"initial placeholder without focus");
    input=frame(true,utf8(u8"中")); result=system.evaluate(scope,fields,commands,{300,200},input);
    check(system.focused()==field.id && result.consume_keyboard && result.consume_left &&
        result.presentation[0].display_text==utf8(u8"中"),"click and committed Unicode input");
    result=system.evaluate(scope,fields,commands,{300,200},input);
    check(result.presentation[0].display_text==utf8(u8"中"),"source frame consumed once");
    result=system.evaluate(scope,fields,commands,{300,200},frame(false,utf8(u8"é😀Z")));
    check(result.presentation[0].display_text==utf8(u8"中é😀"),"grapheme length via shared model");
    result=system.evaluate(scope,fields,commands,{300,200},frame(false,{},SenTwinKey::Backspace));
    check(result.presentation[0].display_text==utf8(u8"中é"),"backspace one emoji");
    system.evaluate(scope,fields,commands,{300,200},frame(false,{},SenTwinKey::Home));
    result=system.evaluate(scope,fields,commands,{300,200},frame(false,{},SenTwinKey::Delete));
    check(result.presentation[0].display_text==utf8(u8"é"),"delete one Chinese grapheme");
    system.evaluate(scope,fields,commands,{300,200},frame(false));
    result=system.evaluate(scope,fields,commands,{300,200},frame(true,{},SenTwinKey::Unknown,200));
    check(!system.focused().valid(),"outside click blurs");
    system.evaluate(scope,fields,commands,{300,200},frame(false));
    fields[0].data.read_only=true;
    result=system.evaluate(scope,fields,commands,{300,200},frame(true,"x"));
    check(system.focused()==field.id && result.presentation[0].display_text==utf8(u8"é"),"readonly focus without mutation");
    fields[0].data.enabled=false;
    result=system.evaluate(scope,fields,commands,{300,200},frame(false,"x"));
    check(!system.focused().valid() && result.presentation.empty(),"disable releases ownership");
    fields[0].data.enabled=true; fields[0].data.interactable=false;
    result=system.evaluate(scope,fields,commands,{300,200},frame(true,"x"));
    check(!system.focused().valid(),"noninteractable cannot focus");
    fields[0].data.interactable=true; fields[0].data.read_only=false;
    system.evaluate(scope,fields,commands,{300,200},frame(false));
    system.evaluate(scope,fields,commands,{300,200},frame(true));
    result=system.evaluate(scope,{},commands,{300,200},frame(false,"old"));
    check(!system.focused().valid() && !result.consume_keyboard && result.presentation.empty(),"deleted field safe");
    system.evaluate(scope,fields,commands,{300,200},frame(true,"a"));
    ++fields[0].component_identity;
    result=system.evaluate(scope,fields,commands,{300,200},frame(false,"b"));
    check(!system.focused().valid() && result.presentation[0].placeholder,"recreated component rejects old focus");
    system.evaluate(scope,fields,commands,{300,200},frame(true,"a"));
    ++scope.scene_generation;
    result=system.evaluate(scope,fields,commands,{300,200},frame(false,"b"));
    check(!system.focused().valid() && result.presentation[0].placeholder,"scene generation invalidates old state");
    fields[0].data.password=true;
    result=system.evaluate(scope,fields,commands,{300,200},frame(true,utf8(u8"中😀")));
    check(result.presentation[0].display_text=="**","password display only contains masks");
    input=frame(false,"stale"); input.ui_pointer_allowed=false;
    result=system.evaluate(scope,fields,commands,{300,200},input);
    check(!system.focused().valid() && !result.consume_keyboard,"window/workspace focus loss releases ownership");
    ++scope.input_generation;
    result=system.evaluate(scope,fields,commands,{300,200},frame(false,"stale"));
    check(!system.focused().valid() && result.presentation[0].placeholder,
        "password is released after workspace loss rather than retained across input generations");
    system.reset(); check(!system.focused().valid(),"Stop reset");

    UiInputFieldCandidate second{GameObjectId("second"),2,{}};
    fields={field,second};commands={rect(field.id,0),rect(second.id,150)};
    system.evaluate(scope,fields,commands,{300,200},frame(true,"a"));
    system.evaluate(scope,fields,commands,{300,200},frame(false));
    result=system.evaluate(scope,fields,commands,{300,200},frame(true,"b",SenTwinKey::Unknown,170));
    check(system.focused()==second.id && !result.presentation[0].focused &&
        result.presentation[0].display_text=="a" && result.presentation[1].display_text=="b",
        "exactly one focus owner when switching fields");
    system.evaluate(scope,fields,commands,{300,200},frame(false));
    auto blocker=rect(GameObjectId("blocker"),0);blocker.canvas_sort_order=10;commands.push_back(blocker);
    system.evaluate(scope,fields,commands,{300,200},frame(true));
    check(!system.focused().valid(),"frontmost raycast graphic prevents click-through focus");

    InputRouter router;
    InputRoutingFrameContext context;
    context.editor_window_valid=true; context.game_view_visible=true; context.game_view_focused=true;
    context.game_view_size_valid=true; context.play_active=true; context.play_session_generation=1;
    context.runtime_text_focus=true;
    device.begin_frame(); device.set_key(SenTwinKey::W,true); device.append_text_utf8("w");
    auto routed=router.route_frame(device,context);
    check(!routed.editor_shortcuts_allowed && routed.runtime.key_down(SenTwinKey::W),"editor respects text focus; UI sees input first");
    InputActionMapDefinition map;
    map.uuid="game";map.name="Game";
    InputActionDefinition action;action.uuid="move";action.name="Move";
    InputBindingDefinition binding;binding.uuid="w";binding.control_path="<Keyboard>/w";
    action.bindings.push_back(binding);map.actions.push_back(action);
    InputActionRuntime actions;
    InputActionAsset asset;asset.uuid="field-test-input";asset.name="Field test input";asset.maps.push_back(map);
    check(actions.set_asset(asset),"game action fixture");
    actions.evaluate(routed.runtime);
    check(actions.value("move") && actions.value("move")->pressed_this_frame,"unconsumed gameplay control is live");
    actions.reset();
    actions.evaluate(routed.runtime.neutralized_keyboard());
    check(actions.value("move") && !actions.value("move")->pressed_this_frame,"consumed edit key cannot trigger gameplay alias");
    device.set_key(SenTwinKey::LeftAlt,true);
    check(router.route_frame(device,context).editor_shortcuts_allowed,"system Alt chord not unconditionally blocked");
    context.runtime_text_focus=false; device.set_key(SenTwinKey::LeftAlt,false);
    check(router.route_frame(device,context).editor_shortcuts_allowed,"editor shortcuts restored without text focus");
    context.runtime_text_focus=true;
    device.begin_frame();device.set_key(SenTwinKey::LeftControl,true);device.set_key(SenTwinKey::Z,true);
    routed=router.route_frame(device,context);
    check(!routed.editor_shortcuts_allowed&&routed.runtime.key_down(SenTwinKey::Z),
        "Ctrl+Z belongs to text editing, not authoring Scene Undo");
    context.runtime_text_uses_super=true;
    device.set_key(SenTwinKey::LeftControl,false);device.set_key(SenTwinKey::LeftSuper,true);
    routed=router.route_frame(device,context);
    check(!routed.editor_shortcuts_allowed&&routed.runtime.key_down(SenTwinKey::Z),
        "Command+Z follows platform policy without escaping to Scene Undo");
    std::cout<<"Runtime InputField: "<<failures<<" failures\n";
    const auto interactions=run_input_field_interaction_tests();
    const auto world=run_world_input_field_tests();
    return failures||interactions||world?1:0;
}
