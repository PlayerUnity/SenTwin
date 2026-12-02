#include "editor/UIEditorPanelState.h"
#include "editor/EditorI18n.h"
#include <array>
#include <iostream>
#include <imgui_internal.h>

int main() {
    using namespace sentwin::editor;
    bool passed = true;
    const auto check = [&](bool value, const char* message) {
        if (!value) { std::cerr << message << '\n'; passed = false; }
    };
    UIEditorPanelState state;
    const auto a = GameObjectId::from_string("canvas-a");
    const auto b = GameObjectId::from_string("canvas-b");
    const std::array both{a, b};
    const std::array only_a{a};
    {
        UIEditorCanvasWorkspace workspace;
        std::array<UIEditorCanvasFrame,2> frames{{{b,{640,480},20},{a,{800,600},-2}}};
        check(workspace.reconcile("p","s",1,frames), "Workspace scope not initialized");
        check(workspace.position(a).x == 0 && workspace.position(b).x == 880, "Stable Sort Order auto placement failed");
        const auto before = workspace.position(a);
        check(workspace.move(b,before) && workspace.hit({10,40}) == b, "Overlapping Canvas hit order differs from paint order");
        const auto saved = workspace.capture();
        UIEditorCanvasWorkspace restored; restored.reconcile("p","s",1,frames); restored.restore(saved);
        check(restored.position(b)==before, "Session observation layout restore failed");
        check(!restored.move(b,{NAN,0}), "Invalid workspace position accepted");
        const auto bounds = workspace.bounds();
        check(bounds.size.x == 800 && bounds.size.y == 632, "Fit All bounds incorrect");
        check(!UIEditorCanvasWorkspace::visible({{1000,1000},{30,30}},bounds), "Offscreen Canvas not culled");
        workspace.reconcile("p","next",2,frames);
        check(workspace.position(b).x==880, "Scene switch retained previous layout");
        workspace.reconcile("other","next",2,std::span(frames).first(1));
        check(workspace.capture().size()==1 && !workspace.move(a,{0,0}), "Deleted Canvas identity survived Project switch");
    }
    check(!state.open(), "New panel must be closed");
    state.reconcile("project-a", "scene-a", 1, both);
    check(!state.canvas_id().valid(), "Closed panel retained a Canvas");
    state.set_open(true);
    state.reconcile("project-a", "scene-a", 1, both, b);
    check(state.canvas_id() == b, "Opening did not select preferred Canvas");
    check(state.select_canvas(a, both), "Canvas selection failed");
    state.reconcile("project-a", "scene-a", 1, both, b);
    check(state.canvas_id() == a, "Hierarchy preference overwrote explicit Canvas choice");
    state.follow_selection(GameObjectId::from_string("text-b"), b, both);
    check(state.canvas_id() == b, "Hierarchy UI selection did not focus corresponding Canvas");
    state.select_canvas(a, both);
    state.follow_selection(GameObjectId::from_string("text-b"), b, both);
    check(state.canvas_id() == a, "Unchanged selection overwrote manual Canvas choice");
    state.follow_selection(GameObjectId::from_string("image-b"), b, both);
    check(state.canvas_id() == b, "New UI selection did not follow Canvas");
    state.follow_selection({}, {}, both);
    check(state.canvas_id() == b, "Blank selection lost active design Canvas");
    state.select_canvas(b, both);
    state.reconcile("project-a", "scene-a", 1, only_a);
    check(state.canvas_id() == a, "Deleted Canvas was retained");
    state.reconcile("project-a", "scene-a", 1, {});
    check(!state.canvas_id().valid() && state.open(), "Deleting last Canvas must enter empty state, not close panel");
    state.reconcile("project-a", "scene-a", 1, both);
    state.select_canvas(b, both);
    state.reconcile("project-a", "scene-b", 2, both);
    check(state.canvas_id() == a, "Scene switch retained old Canvas identity");
    state.select_canvas(b, both);
    state.reconcile("project-b", "scene-b", 2, both);
    check(state.canvas_id() == a, "Project switch retained old Canvas identity");
    state.select_canvas(b, both);
    state.reconcile("project-b", "scene-b", 3, both);
    check(state.canvas_id() == a, "Scene generation change retained old state");
    state.set_open(false);
    check(!state.open() && !state.canvas_id().valid(), "Closing did not clear transient state");
    check(!state.select_canvas(a, both), "Closed panel accepted a Canvas");
    state.set_open(true);
    state.reconcile("", "", 0, both);
    check(!state.canvas_id().valid(), "Invalid scope resolved a Canvas");
    check(!state.select_canvas(a, both), "Invalid scope accepted a Canvas");
    state.clear_scene();
    check(state.open() && !state.canvas_id().valid(), "Lifecycle cleanup changed persisted open preference");
    i18n::set_locale(i18n::Locale::ChineseSimplified);
    check(std::string_view(i18n::window("UI Editor")).ends_with("###UI Editor"), "Localized Dock identity is unstable");
    i18n::set_locale(i18n::Locale::English);
    check(std::string_view(i18n::window("UI Editor")) == "UI Editor", "English Dock identity changed");
    // Real ImGui settings roundtrip without a platform backend or GPU.
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    ImGui::GetIO().DisplaySize = ImVec2(800, 600);
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    ImGui::GetIO().Fonts->SetTexID(1); // CPU fixture only, no GPU sampling.
    ImGui::NewFrame();
    ImGui::Begin("Dock fixture");
    const auto dock = ImGui::DockBuilderAddNode(0x1234, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dock, ImVec2(800, 600));
    ImGui::DockBuilderDockWindow(i18n::window("Scene"), dock);
    ImGui::DockBuilderDockWindow(i18n::window("Game"), dock);
    ImGui::DockBuilderDockWindow(i18n::window("UI Editor"), dock);
    ImGui::DockBuilderFinish(dock);
    ImGui::End();
    ImGui::EndFrame();
    const std::string layout = ImGui::SaveIniSettingsToMemory();
    check(layout.find("[Docking][Data]") != std::string::npos, "Dock tree was not serialized");
    ImGui::DestroyContext();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    ImGui::LoadIniSettingsFromMemory(layout.c_str(), layout.size());
    i18n::set_locale(i18n::Locale::ChineseSimplified);
    const auto* restored = ImGui::FindWindowSettingsByID(ImHashStr(i18n::window("UI Editor")));
    check(restored && restored->DockId == dock, "UI Editor docking was not restored across language/session change");
    ImGui::DestroyContext();
    return passed ? 0 : 1;
}
