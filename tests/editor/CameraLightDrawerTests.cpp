#include "editor/CameraComponentDrawer.h"
#include "editor/DirectionalLightComponentDrawer.h"
#include "editor/InspectorPropertyEditCoordinator.h"
#include "editor/ComponentPropertyCommand.h"
#include "HierarchyTestTarget.h"
#include "scene/ComponentPropertyRegistry.h"
#include "scene/CameraComponent.h"
#include "scene/DirectionalLightComponent.h"
#include "editor/EditorI18n.h"
#include "editor/EditorTheme.h"
#include "editor/LinearColorEdit.h"
#include <imgui_internal.h>
#include <limits>

namespace {
using namespace sentwin::editor;
using namespace sentwin::scene;
void check(bool value, const char* why) { if (!value) throw std::runtime_error(why); }
struct Target : sentwin::tests::HierarchyTestTarget, IComponentPropertyCommandTargetResolver {
    EditorCommandResult validate_component_property(const GameObjectId& id, ComponentType type,
        ComponentPropertyId property, const ComponentPropertyValue& value) const override {
        const auto result = validate_property_value(scene, id, type, property, value);
        return result.success ? EditorCommandResult::ok() : EditorCommandResult::failed(result.error, EditorCommandError::InvalidProperty);
    }
    EditorCommandResult write_component_property(const GameObjectId& id, ComponentType type,
        ComponentPropertyId property, const ComponentPropertyValue& value) override {
        const auto result = write_property(scene, id, type, property, value);
        return result.success ? EditorCommandResult::ok() : EditorCommandResult::failed(result.error, EditorCommandError::InvalidProperty);
    }
};
struct Fixture {
    Target target;
    EditorCommandStack stack;
    EditorEditSession session;
    EditorCommandContext context{"drawer-project", "drawer-scene", 1, &target};
    GameObjectId camera, light;
    Fixture() {
        target.scene.initialize_asset_manager();
        camera = target.scene.create_game_object("Camera").id();
        target.scene.game_object(camera)->add_component<CameraComponent>();
        light = target.scene.create_game_object("Sun").id();
        target.scene.game_object(light)->add_component<DirectionalLightComponent>();
        target.revision_enabled = true; target.revision.initialize_clean(); stack.set_scope(context.command_scope());
    }
    InspectorPropertyEdit operation(ComponentType type, ComponentPropertyId property,
        ComponentPropertyValue value, InspectorPropertyItemEvent event) {
        return {{context.command_scope(), type == ComponentType::Camera ? camera : light, type}, property, std::move(value), event};
    }
    auto apply(InspectorPropertyEdit op, bool editable = true) {
        return InspectorPropertyEditCoordinator::apply(target.scene, stack, session, context, op, editable).command;
    }
    ComponentPropertyValue value(ComponentType type, ComponentPropertyId property) {
        const auto result = read_property(target.scene, type == ComponentType::Camera ? camera : light, type, property);
        check(result.success && result.value.has_value(), "read authoritative property"); return *result.value;
    }
};
void coordinator_tests(Fixture& f) {
    struct Case { ComponentType type; ComponentPropertyId property; ComponentPropertyValue next; };
    const Case cases[]{
        {ComponentType::Camera, ComponentPropertyId::CameraFieldOfViewDegrees, 72.f},
        {ComponentType::Camera, ComponentPropertyId::CameraNearPlane, .3f},
        {ComponentType::Camera, ComponentPropertyId::CameraFarPlane, 50000.f},
        {ComponentType::DirectionalLight, ComponentPropertyId::DirectionalLightColor, glm::vec3(.2f,.3f,.4f)},
        {ComponentType::DirectionalLight, ComponentPropertyId::DirectionalLightIntensity, 3.f},
        {ComponentType::DirectionalLight, ComponentPropertyId::DirectionalLightCastShadows, false},
        {ComponentType::DirectionalLight, ComponentPropertyId::DirectionalLightShadowStrength, .7f},
        {ComponentType::DirectionalLight, ComponentPropertyId::DirectionalLightShadowBias, .02f},
        {ComponentType::DirectionalLight, ComponentPropertyId::DirectionalLightShadowNormalBias, .08f},
        {ComponentType::DirectionalLight, ComponentPropertyId::DirectionalLightShadowDistance, 250.f},
        {ComponentType::DirectionalLight, ComponentPropertyId::DirectionalLightShadowResolution, uint32_t{4096}}
    };
    for (const auto& c : cases) {
        const auto before = f.value(c.type, c.property);
        const auto histories = f.stack.undo_count(), revision = f.target.revision.current_state_id();
        const auto content = f.target.scene.content_generation();
        const auto camera_generation = f.target.scene.camera_generation();
        const auto lighting = f.target.scene.lighting_generation(), shadow = f.target.scene.shadow_settings_generation();
        check(f.apply(f.operation(c.type, c.property, before, {true})).success, "begin property gesture");
        check(f.apply(f.operation(c.type, c.property, c.next, {false,false,false,false,true})).success, "preview property");
        check(f.stack.undo_count() == histories && f.target.revision.current_state_id() == revision, "preview has no history/Revision");
        check(component_property_values_equal(f.value(c.type, c.property), c.next), "preview wrote exact value through Registry");
        check(f.target.scene.content_generation() > content, "preview notified Scene");
        if (c.type == ComponentType::Camera) check(f.target.scene.camera_generation() > camera_generation, "Camera notification");
        else check(f.target.scene.lighting_generation() > lighting, "Lighting notification");
        if (has_change_impact(find_property(c.type,c.property)->change_impact, ComponentPropertyChangeImpact::ShadowSettings))
            check(f.target.scene.shadow_settings_generation() > shadow, "Shadow settings notification");
        check(f.apply(f.operation(c.type, c.property, c.next, {false,true})).success, "finish property gesture");
        check(f.stack.undo_count() == histories + 1 && !f.session.active(), "one history per gesture");
        check(f.stack.undo(f.context).success && component_property_values_equal(f.value(c.type,c.property),before), "property Undo");
        check(f.stack.redo(f.context).success && component_property_values_equal(f.value(c.type,c.property),c.next), "property Redo");
        check(f.stack.undo(f.context).success, "restore fixture property");
    }
    const auto type = ComponentType::Camera; const auto property = ComponentPropertyId::CameraFieldOfViewDegrees;
    const auto before = f.value(type,property); const auto histories = f.stack.undo_count();
    check(f.apply(f.operation(type,property,before,{true})).success, "begin no-change");
    check(f.apply(f.operation(type,property,before,{false,true})).success && f.stack.undo_count()==histories, "no-change no history");
    check(f.apply(f.operation(type,property,before,{true})).success, "begin multi-preview");
    for(float value : {60.f,70.f,80.f}) check(f.apply(f.operation(type,property,value,{false,false,false,false,true})).success,"continuous preview");
    check(f.apply(f.operation(type,property,80.f,{false,false,false,true})).success && !f.session.active() &&
        component_property_values_equal(f.value(type,property),before) && f.stack.undo_count()==histories,"Escape restores original");
    for(const ComponentPropertyValue invalid : {ComponentPropertyValue{180.f}, ComponentPropertyValue{true},
        ComponentPropertyValue{std::numeric_limits<float>::quiet_NaN()}}) {
        check(f.apply(f.operation(type,property,before,{true})).success,"begin invalid preview");
        check(f.apply(f.operation(type,property,70.f,{false,false,false,false,true})).success,"valid preview before invalid");
        check(!f.apply(f.operation(type,property,invalid,{false,false,false,false,true})).success && !f.session.active() &&
            component_property_values_equal(f.value(type,property),before) && f.stack.undo_count()==histories,"invalid input rolls back without partial history");
    }
    check(!f.apply(f.operation(type,property,70.f,{true}),false).success && !f.session.active(),"read-only rejected");
    auto stale=f.operation(type,property,70.f,{true}); ++stale.target.scope.scene_generation;
    check(!f.apply(stale).success && !f.session.active(),"stale operation rejected");
    // A stale cached name target must not claim this new property transaction
    // merely because both use EditorEditSource::Inspector.
    HierarchyController names;
    const auto name=f.target.scene.game_object(f.camera)->name();
    check(names.edit_name(f.target.scene,f.stack,f.session,f.context,f.camera,name,name,
        {true}).success,"begin shared name fixture");
    check(InspectorPropertyEditCoordinator::finish_before_begin(f.stack,f.session,f.context).command.success,"finish name fixture");
    check(f.apply(f.operation(type,property,75.f,{true,false,false,false,true})).success,"begin property after name");
    names.edit_name(f.target.scene,f.stack,f.session,f.context,f.camera,name,name,{false,false,false,true});
    check(f.session.active() && f.session.descriptor().property_id==property,"name handler cannot cancel property session");
    check(f.apply(f.operation(type,property,75.f,{false,false,false,true})).success,"cancel shared-session fixture");
    check(f.apply(f.operation(type,property,75.f,{true,false,false,false,true})).success,"begin Scene-close fixture");
    InspectorPropertyEditCoordinator::reconcile(nullptr,f.stack,f.session,f.context,f.camera,true,false,false);
    check(!f.session.active() && component_property_values_equal(f.value(type,property),before),"Scene close cancels safely with original scope");
    for(bool focus_lost : {false,true}) {
        check(f.apply(f.operation(type,property,75.f,{true,false,false,false,true})).success,"begin reconciliation edit");
        check(InspectorPropertyEditCoordinator::reconcile(&f.target.scene,f.stack,f.session,f.context,
            focus_lost?f.camera:f.light,true,false,focus_lost).success && !f.session.active(),"selection/focus loss finishes edit");
        check(f.stack.undo_count()==histories+1 && f.stack.undo(f.context).success,"reconciliation one history and Undo");
    }
    check(f.apply(f.operation(type,property,75.f,{true,false,false,false,true})).success,"begin Scope edit");
    auto new_context=f.context; ++new_context.scene_generation;
    const auto content=f.target.scene.content_generation();
    InspectorPropertyEditCoordinator::reconcile(&f.target.scene,f.stack,f.session,new_context,f.camera,true,false,false);
    check(!f.session.active() && f.target.scene.content_generation()==content,"new Scope discards old result without wrong-generation write");
    check(write_property(f.target.scene,f.camera,type,property,before).success,"fixture restore after Scope rejection");
    check(f.apply(f.operation(type,property,75.f,{true,false,false,false,true})).success,"begin remove-component edit");
    check(f.target.scene.game_object(f.camera)->remove_component(type),"remove fixture component");
    InspectorPropertyEditCoordinator::reconcile(&f.target.scene,f.stack,f.session,f.context,f.camera,true,false,false);
    check(!f.session.active() && f.stack.undo_count()==histories,"removed component ends session without history");
    check(!InspectorPropertyEditCoordinator::read_camera(f.target.scene,{f.context.command_scope(),f.camera,type},f.context.command_scope()),"missing snapshot unavailable");
    f.target.scene.game_object(f.camera)->add_component<CameraComponent>();
    check(f.apply(f.operation(type,property,75.f,{true,false,false,false,true})).success,"begin delete-target edit");
    check(f.target.scene.remove_game_object_for_command(f.camera),"delete fixture object");
    InspectorPropertyEditCoordinator::reconcile(&f.target.scene,f.stack,f.session,f.context,f.camera,true,false,false);
    check(!f.session.active() && f.stack.undo_count()==histories,"deleted object ends session without history");
}

void drawer_input_tests() {
    Fixture f;
    ImGui::CreateContext(); auto& io=ImGui::GetIO(); io.IniFilename=nullptr;
    io.DisplaySize={800,700}; io.DeltaTime=1.f/60;
    io.BackendFlags|=ImGuiBackendFlags_RendererHasTextures;
    ImGui::GetPlatformIO().Renderer_TextureMaxWidth=4096; ImGui::GetPlatformIO().Renderer_TextureMaxHeight=4096;
    io.Fonts->AddFontDefault(); EditorTheme::apply(1); i18n::set_locale(i18n::Locale::English);
    // UI-global color options must not silently switch stored linear factors
    // to integer/Hex semantics or quantize them without an edit.
    ImGui::SetColorEditOptions(ImGuiColorEditFlags_Uint8 | ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_InputRGB);
    ImGui::NewFrame();ImGui::Begin("Linear color fixture");
    float linear[]{.18f,.5f,2.f,.35f};
    check(!linear_color_edit4("Color",linear) && linear[0]==.18f && linear[1]==.5f && linear[2]==2.f && linear[3]==.35f,
        "Passive color control converted/clamped linear RGB or Alpha");
    check((linear_color_edit_flags & ImGuiColorEditFlags_Float) &&
        (linear_color_edit_flags & ImGuiColorEditFlags_DisplayRGB) && (linear_color_edit_flags & ImGuiColorEditFlags_NoOptions),
        "Material/light controls do not share explicit linear-float semantics");
    ImGui::End();ImGui::Render();
    bool light=false, advanced=false; ImVec2 first{},last{}; ImGuiID first_id=0,last_id=0;
    const auto draw=[&] {
        ImGui::NewFrame(); ImGui::SetNextWindowPos({0,0}); ImGui::SetNextWindowSize({420,650});
        ImGui::Begin("Drawer fixture"); first=ImGui::GetCursorScreenPos();
        first.x+=EditorTheme::InspectorRows::field_offset(ImGui::GetContentRegionAvail().x)+16.0f; first.y+=8.0f;
        const InspectorPropertyTarget target{f.context.command_scope(),light?f.light:f.camera,
            light?ComponentType::DirectionalLight:ComponentType::Camera};
        first_id=ImGui::GetID(i18n::text("FOV"));
        const auto apply=[&](const auto& operations) {for(const auto& operation:operations) {
            check(operation.target.object==target.object && operation.target.component==target.component,"Drawer stable target");
            check(f.apply(operation).success,"Drawer operation through independent coordinator");
        }};
        if(light) {
            const auto edits=draw_directional_light_component_fields(target,*InspectorPropertyEditCoordinator::read_light(f.target.scene,target,target.scope));
            check(edits.size()==5 || edits.size()==8,"common shadow fields render independently of Advanced");
            advanced=edits.size()==8;
            apply(edits);
        } else apply(draw_camera_component_fields(target,*InspectorPropertyEditCoordinator::read_camera(f.target.scene,target,target.scope)));
        const auto lo=ImGui::GetItemRectMin(),hi=ImGui::GetItemRectMax(); last={(lo.x+hi.x)/2,(lo.y+hi.y)/2};
        last_id=ImGui::GetItemID();
        if (!light || advanced)
            check(last_id==ImGui::GetID(i18n::text(light?"Shadow Resolution":"Far")),"last control ID unchanged, no added ID scope");
        ImGui::End(); ImGui::Render();
    };
    const auto mouse=[&](ImVec2 pos,bool down) {io.AddMousePosEvent(pos.x,pos.y);io.AddMouseButtonEvent(0,down);draw();};
    draw();draw();const auto before=f.value(ComponentType::Camera,ComponentPropertyId::CameraFieldOfViewDegrees);
    const auto origin=first;mouse(origin,false);mouse(origin,true);
    check(GImGui->ActiveId==first_id,"FOV retains original active control ID");
    mouse({origin.x+40,origin.y},true);mouse({origin.x+65,origin.y},true);
    check(f.session.active() && f.stack.undo_count()==0,"real ImGui drag previews without history");
    mouse({origin.x+65,origin.y},false);
    check(!f.session.active() && f.stack.undo_count()==1 && !component_property_values_equal(before,
        f.value(ComponentType::Camera,ComponentPropertyId::CameraFieldOfViewDegrees)),"real drag releases one command");
    check(f.target.scene.extract_render_data().camera.field_of_view_degrees==std::get<float>(f.value(ComponentType::Camera,ComponentPropertyId::CameraFieldOfViewDegrees)),"Camera reaches SceneRenderData");
    check(f.stack.undo(f.context).success,"restore drag before typed input");
    io.AddKeyEvent(ImGuiMod_Ctrl,true);mouse(origin,false);mouse(origin,true);mouse(origin,false);
    io.AddKeyEvent(ImGuiMod_Ctrl,false);io.AddInputCharactersUTF8("85");draw();
    io.AddKeyEvent(ImGuiKey_Enter,true);draw();io.AddKeyEvent(ImGuiKey_Enter,false);draw();
    check(f.stack.undo_count()==1 && !f.session.active() &&
        std::get<float>(f.value(ComponentType::Camera,ComponentPropertyId::CameraFieldOfViewDegrees))==85.f,
        "native numeric input Enter commits one command");
    light=true;draw();draw();
    check(!advanced,"Advanced is collapsed by default");
    const auto header=last;
    mouse(header,false);mouse(header,true);mouse(header,false);draw();
    check(advanced,"native Advanced header reveals shadow controls");
    const auto combo=last;mouse(combo,false);mouse(combo,true);mouse(combo,false);draw();
    check(!GImGui->OpenPopupStack.empty(),"shadow resolution popup opens");
    auto* popup=GImGui->OpenPopupStack.back().Window;check(popup!=nullptr,"shadow resolution popup window");
    const auto option=ImVec2{popup->Pos.x+35,popup->DC.CursorStartPos.y+2*ImGui::GetTextLineHeightWithSpacing()+6};
    mouse(option,false);mouse(option,true);mouse(option,false);
    check(f.target.scene.extract_render_data().directional_light.shadow_resolution==4096 &&
        f.stack.undo_count()==2 && !f.session.active(),"native Combo selection commits one shadow command");
    check(f.stack.undo(f.context).success && f.target.scene.extract_render_data().directional_light.shadow_resolution==2048,"shadow command Undo updates render data");
    draw();const auto color_before=f.value(ComponentType::DirectionalLight,ComponentPropertyId::DirectionalLightColor);
    const auto color_position=first;mouse(color_position,false);mouse(color_position,true);
    const auto* window=ImGui::FindWindowByName("Drawer fixture");
    const auto color_scope=ImHashStr(i18n::text("Color"),0,window->ID);
    check(GImGui->ActiveId==ImHashStr("##X",0,color_scope),"aligned red channel retains its original ID");
    mouse({color_position.x-30,color_position.y},true);mouse({color_position.x-50,color_position.y},true);
    check(f.session.active() && f.stack.undo_count()==1,"native ColorEdit3 previews without adding history");
    mouse({color_position.x-50,color_position.y},false);
    check(f.stack.undo_count()==2 && !f.session.active() && !component_property_values_equal(color_before,
        f.value(ComponentType::DirectionalLight,ComponentPropertyId::DirectionalLightColor)),"native ColorEdit3 gesture commits one command");

    // Leaving a typed bias preview by closing Advanced must deliver deactivation.
    const auto bias_id=ImHashStr(i18n::text("Shadow Bias"),0,window->ID);
    ImVec2 bias{};
    for (float y=header.y+8.0f; y<last.y; y+=4.0f) {
        mouse({first.x,y},false);
        if (GImGui->HoveredId==bias_id) { bias={first.x,y}; break; }
    }
    check(bias.y>0.0f,"Advanced bias retains its original ID");
    io.AddKeyEvent(ImGuiMod_Ctrl,true);mouse(bias,true);mouse(bias,false);
    io.AddKeyEvent(ImGuiMod_Ctrl,false);io.AddInputCharactersUTF8("0.025");draw();
    check(f.session.active() && f.stack.undo_count()==2,"typed bias previews before deactivation");
    const ImVec2 arrow{window->DC.CursorStartPos.x+8.0f,header.y};
    mouse(arrow,false);mouse(arrow,true);mouse(arrow,false);draw();
    check(!advanced && !f.session.active() && f.stack.undo_count()==3 &&
        std::get<float>(f.value(ComponentType::DirectionalLight,ComponentPropertyId::DirectionalLightShadowBias))==0.025f,
        "closing Advanced commits the typed bias once");
    ImGui::DestroyContext();
}
}

int run_camera_light_drawer_tests() {
    try {
        Log::init(std::filesystem::temp_directory_path()/"sentwin_drawer_tests","SenTwinCameraLightDrawerTests");
        {Fixture f;coordinator_tests(f);}
        drawer_input_tests();
        std::cout<<"Camera/DirectionalLight Drawer and shared property coordination passed\n";return 0;
    }catch(const std::exception& error){if(ImGui::GetCurrentContext())ImGui::DestroyContext();std::cerr<<error.what()<<'\n';return 1;}
}
