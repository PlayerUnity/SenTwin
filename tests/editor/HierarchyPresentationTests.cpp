#include "editor/HierarchyPresentation.h"
#include "editor/EditorTheme.h"
#include "editor/HierarchyInteraction.h"
#include "editor/EditorIconAtlas.h"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <initializer_list>

using namespace sentwin::editor;
static void check(bool value,const char* message) {
    if(!value) {std::fprintf(stderr,"%s\n",message);std::exit(1);}
}
int main() {
    ImGui::CreateContext();
    auto& io=ImGui::GetIO();io.IniFilename=nullptr;
    io.DisplaySize={900,600};io.DeltaTime=1.0f/60;
    io.BackendFlags|=ImGuiBackendFlags_RendererHasTextures;
    ImGui::GetPlatformIO().Renderer_TextureMaxWidth=4096;
    ImGui::GetPlatformIO().Renderer_TextureMaxHeight=4096;
    io.Fonts->AddFontDefault();
    icons::reset();
    check(icons::component(ComponentType::Rigidbody)=="components/component_rigidbody","Rigidbody icon mapping");
    check(icons::component(ComponentType::UIRect).empty(),"Do not invent Rect artwork");
    check(icons::component(ComponentType::Unknown).empty(),"Unknown component keeps fallback");
    check(hierarchy_row_mutable(HierarchyRowKind::Object),"Objects editable");
    check(hierarchy_row_mutable(HierarchyRowKind::ModelInstance),"Instances editable");
    check(!hierarchy_row_mutable(HierarchyRowKind::SourceNode),"Source nodes read-only");
    check(!hierarchy_row_mutable(HierarchyRowKind::Scene),"Title not object");
    ImVec2 row_pos{};float arrow=0,label=0;
    bool keyboard_ok=false,down_pressed=false;
    auto frame=[&](float mouse_x,float mouse_y,bool down,bool children,int count,
        HierarchyRowState state=HierarchyRowState::Loading,
        HierarchyRowKind kind=HierarchyRowKind::ModelInstance) {
        io.AddMousePosEvent(mouse_x,mouse_y);io.AddMouseButtonEvent(0,down);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({500,400});
        ImGui::Begin("Hierarchy",nullptr,ImGuiWindowFlags_NoSavedSettings);
        keyboard_ok=hierarchy_keyboard_allowed({
            ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows),true,
            io.WantTextInput,ImGui::IsAnyItemActive(),false,false,!io.AppFocusLost});
        down_pressed=ImGui::IsKeyPressed(ImGuiKey_DownArrow);
        ImGui::BeginChild("Rows",{0,0},ImGuiChildFlags_None,ImGuiWindowFlags_NoNavInputs);
        row_pos=ImGui::GetCursorScreenPos();
        auto g=hierarchy_row_geometry(0);arrow=g.arrow_x+2;label=g.label_x+2;
        auto r=draw_hierarchy_row({"Model",0,kind,state,children});
        ImGuiListClipper clipper;clipper.Begin(count,hierarchy_row_stride());int visible=0;
        while(clipper.Step()) for(int i=clipper.DisplayStart;i<clipper.DisplayEnd;++i) {
            ImGui::PushID(i);draw_hierarchy_row({"Node",1,HierarchyRowKind::SourceNode});ImGui::PopID();++visible;
        }
        check(visible<40,"Large hierarchy must clip visible rows");
        ImGui::EndChild();ImGui::End();ImGui::Render();
        for(auto* t:ImGui::GetPlatformIO().Textures) {
            if(t->Status==ImTextureStatus_WantCreate)t->SetTexID(1);
            if(t->Status==ImTextureStatus_WantCreate||t->Status==ImTextureStatus_WantUpdates)t->SetStatus(ImTextureStatus_OK);
        }
        return r;
    };
    for(float dpi:{1.0f,1.25f,1.5f,2.0f}) {
        EditorTheme::apply(dpi);
        auto a=hierarchy_row_geometry(0),b=hierarchy_row_geometry(2);
        check(a.stride==b.stride&&a.height==b.height,"Uniform row metrics");
        check(std::abs(b.arrow_x-a.arrow_x-EditorTheme::px(28))<.01f,"Parent child indent");
        frame(-100,-100,false,true,10000);frame(-100,-100,false,true,10000);
        const auto x=row_pos.x+arrow,y=row_pos.y+5;
        auto click=frame(x,y,true,true,10000);
        check(click.arrow_clicked&&!click.name_clicked&&click.open,"Arrow only expands");
        frame(x,y,false,true,10000);
        click=frame(row_pos.x+label,row_pos.y+5,true,true,10000);
        check(click.name_clicked&&!click.arrow_clicked&&!click.open,"Name only selects");
        frame(-100,-100,false,false,0);
        for(auto state:{HierarchyRowState::Loading,HierarchyRowState::Missing,HierarchyRowState::Failed}) {
            check(*hierarchy_state_label(state),"Compact state label exists");
            const auto r=frame(-100,-100,false,false,0,state);
            check(std::abs(r.max.y-r.min.y-a.height)<.01f,"Loading/Missing/Failed preserve row height");
        }
        const auto source=frame(-100,-100,false,false,0,HierarchyRowState::None,HierarchyRowKind::SourceNode);
        check(std::abs(source.max.y-source.min.y-a.height)<.01f,"Source badge preserves row height");
    }
    io.ConfigFlags|=ImGuiConfigFlags_NavEnableKeyboard;
    EditorTheme::apply(1);
    frame(-100,-100,false,false,10000);
    frame(row_pos.x+label,row_pos.y+5,true,false,10000);
    frame(row_pos.x+label,row_pos.y+5,false,false,10000);
    io.AddKeyEvent(ImGuiKey_DownArrow,true);
    frame(-100,-100,false,false,10000);
    check(keyboard_ok&&down_pressed,"Focused row list must keep arrows for stable-ID selection, not ImGui child navigation");
    io.AddKeyEvent(ImGuiKey_DownArrow,false);
    frame(-100,-100,false,false,0);
    icons::texture=std::make_unique<ImTextureData>();
    icons::texture->Create(ImTextureFormat_RGBA32,32,32);
    icons::texture->SetTexID(2);
    icons::texture->SetStatus(ImTextureStatus_OK);
    icons::entries[0].w=16;icons::entries[0].h=32;
    *static_cast<ImU32*>(icons::texture->GetPixelsAt(0,0))=IM_COL32(37,93,171,255);
    // Simulate atlas growth from lazy CJK glyph loading: draw must re-query UVs.
    io.Fonts->AddCustomRect(512,512);
    check(*static_cast<ImU32*>(icons::texture->GetPixelsAt(0,0))==IM_COL32(37,93,171,255),
        "Font atlas growth cannot alter the separate editor icon pixels");
    ImGui::NewFrame();ImGui::Begin("Icon tests");
    auto* icon_draw=ImGui::GetWindowDrawList();
    const auto origin=ImGui::GetCursorScreenPos();
    const int before=icon_draw->VtxBuffer.Size;
    check(icons::draw(*icon_draw,origin,32,"font"),"Registered image draws after atlas resize");
    check(icon_draw->VtxBuffer.Size==before+4,"One image quad only; no input widget");
    check(!icons::draw(*icon_draw,origin,32,"missing"),"Missing artwork falls back");
    check(!icons::draw(*icon_draw,origin,0,"font"),"Zero extent safe");
    icons::reset();
    check(!icons::draw(*icon_draw,origin,32,"font"),"Reset removes stale rectangle identity");
    ImGui::End();ImGui::Render();
    icons::texture.reset();
    ImGui::DestroyContext();
    return 0;
}
