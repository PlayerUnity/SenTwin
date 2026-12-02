#include "editor/ProfilerPanel.h"
#include "editor/EditorI18n.h"
#include "editor/EditorTheme.h"
#include <imgui_internal.h>
#include <iostream>
using namespace sentwin::editor;
void check(bool v,const char* message){if(!v)throw std::runtime_error(message);}
void textures(){for(auto* t:ImGui::GetPlatformIO().Textures){if(t->Status==ImTextureStatus_WantCreate)t->SetTexID(1);if(t->Status==ImTextureStatus_WantCreate||t->Status==ImTextureStatus_WantUpdates)t->SetStatus(ImTextureStatus_OK);}}
int main()try{
    ImGui::CreateContext();auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.DisplaySize={1280,1000};io.DeltaTime=1.f/60;
    io.ConfigFlags|=ImGuiConfigFlags_NavEnableKeyboard|ImGuiConfigFlags_DockingEnable;io.BackendFlags|=ImGuiBackendFlags_RendererHasTextures;
    ImGui::GetPlatformIO().Renderer_TextureMaxWidth=4096;ImGui::GetPlatformIO().Renderer_TextureMaxHeight=4096;io.Fonts->AddFontDefault();EditorTheme::apply();i18n::set_locale(i18n::Locale::English);
    ProfilerPanel panel;std::string display;uint64_t reads=0;
    const auto resources=[&]{++reads;return prof::ResourceSample{};};
    const auto frame=[&](bool collapsed=false){textures();ImGui::NewFrame();if(panel.session.open){ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({1200,950});ImGui::SetNextWindowCollapsed(collapsed);}
        ImGui::LogToBuffer();panel.draw();display=ImGui::GetCurrentContext()->LogBuffer.c_str();ImGui::LogFinish();ImGui::Render();};
    frame();panel.session.tick(1,{},resources);check(!reads&&!panel.session.snapshots,"closed read");panel.session.open=true;frame();frame();
    check(display.find("No published sample yet")!=std::string::npos,"missing N/A feedback");
    auto snapshot=std::make_shared<prof::CaptureSnapshot>();snapshot->capture=1;
    prof::FrameSample f;f.id=12;f.capture=1;f.valid=true;f.host_span_ms=10;f.recorded[size_t(prof::Stage::EditorUi)]=true;f.exclusive[size_t(prof::Stage::EditorUi)]=3;f.inclusive[size_t(prof::Stage::EditorUi)]=5;snapshot->frames.push(f);
    panel.session.model.consume(snapshot);frame();check(display.find("P50")!=std::string::npos&&display.find("CPU Host span")!=std::string::npos,"overview missing");
    auto* window=ImGui::FindWindowByName(i18n::window("Profiler"));check(window,"panel missing");const auto id=window->ID;
    const auto click=[&](const char* label){auto* w=ImGui::FindWindowByName(i18n::window("Profiler"));ImGui::ActivateItemByID(w->GetID(label));frame();};
    prof::set_capture(true,true);click("Pause display");check(panel.session.model.paused&&prof::capture_enabled.load(),"pause stopped engine sampling");
    const auto old=panel.session.model.snapshot;panel.session.tick(1000000000,{},resources);check(panel.session.model.snapshot==old&&!reads,"paused reads");
    click("Select spike");check(panel.session.model.selected_frame==12,"spike failed");
    auto* w=ImGui::FindWindowByName("Profiler");ImGui::ActivateItemByID(ImHashStr("CPU / GPU stages",0,w->GetID("ProfilerTabs")));frame();frame();
    check(display.find("Exclusive")!=std::string::npos&&display.find("No matching completed submission")!=std::string::npos,"CPU/GPU tab unavailable");
    w=ImGui::FindWindowByName("Profiler");ImGui::ActivateItemByID(ImHashStr("Tasks and budgets",0,w->GetID("ProfilerTabs")));frame();frame();
    check(display.find("Task type")!=std::string::npos&&display.find("No published resource observation")!=std::string::npos,"tasks/budgets tab missing N/A");
    click("Live task and budget status");check(!panel.session.model.lightweight,"light status toggle");frame();check(display.find("Live task and budget status disabled")!=std::string::npos,"disabled status display");
    click("Live task and budget status");check(panel.session.model.lightweight,"light status did not resume");
    click("Export sample");panel.session.tick(2000000000,{},resources);frame();check(display.find("Export destination unavailable")!=std::string::npos,"structured export error missing");
    frame(true);panel.session.model.paused=false;panel.session.tick(3000000000,{},resources);check(!reads,"collapsed snapshot");frame();
    i18n::set_locale(i18n::Locale::ChineseSimplified);EditorTheme::apply(1.5f);frame();frame();
    check(ImGui::FindWindowByName(i18n::window("Profiler"))->ID==id,"locale changed docking identity");
    check(std::string_view(i18n::text("Clear diagnostic history"))!="Clear diagnostic history","missing localization");
    check(ImGui::GetDrawData()->TotalVtxCount>0,"panel produced no geometry");panel.session.open=false;frame();panel.session.tick(4000000000,{},resources);check(!reads,"hidden snapshot");
    i18n::set_locale(i18n::Locale::English);panel.session.open=true;frame();click("Stop sampling");check(prof::pending_capture_mode.load()==0,"stop did not request original collector");
    {prof::Frame boundary(false,nullptr);}check(!prof::capture_enabled.load(),"stop not applied at host boundary");
    frame();click("Start sampling");check(prof::pending_capture_mode.load()==1,"start did not request original collector");
    {prof::Frame boundary(false,nullptr);}check(prof::capture_enabled.load(),"start not applied");
    frame();click("Clear diagnostic history");check(prof::pending_history_clear.load()&&!panel.session.model.snapshot,"clear did not defer and reset display");
    {prof::Frame boundary(false,nullptr);}check(!prof::pending_history_clear.load(),"clear never reached host boundary");
    ImGui::DestroyContext();std::cout<<"Independent Profiler panel states, tabs, N/A, DPI and stable docking identity passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
