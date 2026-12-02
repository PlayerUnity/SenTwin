#include "editor/EditorPicker.h"
#include "editor/EditorTheme.h"
#include <imgui_internal.h>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <initializer_list>
#include <limits>

using namespace sentwin::editor;
namespace {
void check(bool condition, const char* message) {
    if (!condition) { std::fprintf(stderr, "Picker: %s\n", message); std::exit(1); }
}
std::vector<PickerItem> items() {
    return {{"blocked", "Already added", "duplicate", "Physics", false, "Already added"},
            {"box", "Box Collider", "Box", "Physics", true, {}},
            {"sphere", "Sphere Collider", "Sphere", "Physics", true, {}},
            {"a", "共享材质.mat", "中文 文件夹/A/共享材质.mat", "Materials", true, {}},
            {"b", "共享材质.mat", "中文 文件夹/B/共享材质.mat", "Materials", true, {}}};
}
void acknowledge() {
    for (auto* texture : ImGui::GetPlatformIO().Textures) {
        if (texture->Status == ImTextureStatus_WantCreate) texture->SetTexID(1);
        if (texture->Status == ImTextureStatus_WantCreate || texture->Status == ImTextureStatus_WantUpdates)
            texture->SetStatus(ImTextureStatus_OK);
    }
}
}
int main() {
    PickerModel model;
    auto data = items(); data.push_back(data.front());
    model.open("ProjectA/Scene1/Object1", std::move(data), "sphere");
    check(model.items().size() == 5 && model.confirm() == "sphere", "Stable IDs, deduplication, current selection");
    model.search("cOlLiDeR");
    check(model.visible().size() == 2 && model.confirm() == "box", "Case-insensitive search");
    const auto count = model.filter_count();
    for (int i=0; i<1000; ++i) model.search("cOlLiDeR");
    check(model.filter_count() == count, "Unchanged query must reuse filtered indexes");
    model.move(1); check(model.confirm() == "sphere", "Down navigation");
    model.move(1); check(model.confirm() == "box", "Deterministic wrap");
    model.search(""); model.category("Physics");
    model.move(-1); check(model.confirm() == "sphere", "Disabled rows must be skipped");
    model.select(0); check(model.confirm() == "sphere", "Disabled row must not activate");
    model.category("Materials"); model.search("文件夹/B");
    check(model.visible().size() == 1 && model.confirm() == "b", "UTF-8 path and duplicate display names");
    model.search("does not exist"); model.move(1);
    check(model.visible().empty() && !model.confirm(), "Empty search must not confirm hidden previous selection");
    check(!model.current("ProjectB/Scene1/Object1"), "Cross-project scope must fail");
    model.clear(); check(!model.active() && !model.confirm() && model.items().empty(), "Cancel clears values and selection");
    model.open("scope", {{"x","Disabled",{}, {},false,"reason"}}); model.move(1);
    check(!model.confirm(), "All disabled must be safe");
    std::vector<PickerItem> large;
    for (int i=0;i<10000;++i) large.push_back({std::to_string(i), "Asset " + std::to_string(i), {}, {}, true, {}});
    model.open("scope", std::move(large));
    check(model.visible().size() == 10000, "Large registry snapshot");
    for (float dpi : {1.f,1.25f,1.5f,2.f}) {
        const auto rect = fit_editor_popup({100,50}, {800*dpi,600*dpi}, {9000,9000}, {360*dpi,440*dpi});
        check(rect.position.x + rect.size.x <= 100+800*dpi && rect.position.y + rect.size.y <= 50+600*dpi,
            "Popup must fit bottom/right work area");
    }
    const auto tiny = fit_editor_popup({0,0},{10,8},{-50,-60},{360,440});
    check(tiny.size.x == 10 && tiny.size.y == 8 && tiny.position.x == 0 && tiny.position.y == 0, "Tiny work area");
    const auto invalid = fit_editor_popup({0,0},{0,0},{NAN,NAN},{INFINITY,INFINITY});
    check(std::isfinite(invalid.position.x) && invalid.size.x >= 1, "Invalid geometry");

    ImGui::CreateContext();
    auto& io = ImGui::GetIO(); io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ImGui::GetPlatformIO().Renderer_TextureMaxWidth = 4096;
    ImGui::GetPlatformIO().Renderer_TextureMaxHeight = 4096;
    io.Fonts->AddFontDefault(); EditorTheme::apply();
    io.DisplaySize = {800,600}; io.DeltaTime = 1.f/60;
    EditorPickerState state;
    int accepted = 0;
    std::string chosen;
    for (int frame=0;frame<8;++frame) {
        acknowledge();
        if (frame == 4) io.AddKeyEvent(ImGuiKey_DownArrow,true);
        if (frame == 5) io.AddKeyEvent(ImGuiKey_DownArrow,false);
        if (frame == 6) io.AddKeyEvent(ImGuiKey_Enter,true);
        if (frame == 7) io.AddKeyEvent(ImGuiKey_Enter,false);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0,0}); ImGui::SetNextWindowSize({800,600});
        ImGui::Begin("Host"); ImGui::Button("Open");
        if (frame == 1) state.open("Picker", "scope", {{"one","One",{}, {},true,{}},{"two","Two",{}, {},true,{}}});
        if (auto id = draw_editor_picker("Picker", "Assets", state, "scope")) { ++accepted; chosen=*id; }
        ImGui::End(); ImGui::Render(); acknowledge();
    }
    check(accepted == 1 && chosen == "two", "Focused search Up/Down+Enter must activate exactly once");
    check(!state.model.active(), "Confirmed popup must release its state");
    for (int scenario=0;scenario<4;++scenario) {
        for (int frame=0;frame<7;++frame) {
            acknowledge();
            if (scenario==0 && frame==4) io.AddKeyEvent(ImGuiKey_Escape,true);
            if (scenario==0 && frame==5) io.AddKeyEvent(ImGuiKey_Escape,false);
            if (scenario==1 && frame==4) io.AddFocusEvent(false);
            if (scenario==1 && frame==5) io.AddFocusEvent(true);
            if (scenario==3 && frame==4) {
                io.AddMousePosEvent(790,590); io.AddMouseButtonEvent(0,true);
            }
            if (scenario==3 && frame==5) io.AddMouseButtonEvent(0,false);
            ImGui::NewFrame(); update_editor_popup_focus();
            ImGui::Begin("Host"); ImGui::Button("Open");
            if (frame==1) state.open("Picker", "scope", items());
            const auto result = draw_editor_picker("Picker", "Assets", state,
                scenario==2 && frame>=4 ? "new-scene" : "scope");
            check(!result, "Escape/focus loss/scope invalidation/outside click must not confirm");
            ImGui::End(); ImGui::Render(); acknowledge();
        }
        check(!state.model.active(), "Canceled popup must not retain old scope or assets");
    }
    // Losing application focus closes transient menus but must not silently
    // dismiss a Save/Discard/Cancel-style modal confirmation.
    for (int frame=0;frame<6;++frame) {
        acknowledge();
        if (frame==3) io.AddFocusEvent(false);
        if (frame==4) io.AddFocusEvent(true);
        ImGui::NewFrame(); update_editor_popup_focus();
        ImGui::Begin("Host");
        if (frame==1) ImGui::OpenPopup("Confirmation");
        if (ImGui::BeginPopupModal("Confirmation",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("Unsaved data"); ImGui::EndPopup();
        }
        if (frame>=2) check(ImGui::IsPopupOpen("Confirmation"), "Focus loss must preserve modal confirmations");
        if (frame==5) ImGui::ClosePopupToLevel(0,false);
        ImGui::End(); ImGui::Render(); acknowledge();
    }
    // Model-level lifetime rejection is also used by Inspector when selection,
    // scene, project, target object or Play scope changes.
    state.model.open("old", items()); state.validate("new");
    check(!state.model.active(), "Stale selection must be canceled");
    ImGui::DestroyContext();
    return 0;
}
