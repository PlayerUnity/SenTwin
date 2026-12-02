#include "editor/UIEditorOverlapMenu.h"
#include "editor/EditorSelection.h"
#include "editor/EditorI18n.h"
#include "editor/EditorTheme.h"
#include "editor/EditorCommandStack.h"
#include "editor/SceneRevisionState.h"
#include "scene/Scene.h"
#include "scene/UICanvasComponent.h"
#include "scene/UIRectComponent.h"
#include "scene/UIImageComponent.h"
#include "core/Log.h"
#include <imgui_internal.h>
#include <iostream>
#include <stdexcept>
#include <filesystem>

namespace {
using namespace sentwin::editor;
void check(bool value, const char* why) { if (!value) throw std::runtime_error(why); }
struct Fixture {
    Scene scene;
    EditorSelection selection;
    EditorCommandStack commands;
    SceneRevisionState revision;
    UIEditorOverlapMenu menu;
    UIEditorInteraction interaction;
    UIEditorPickScope scope{"menu-project", "menu-scene", 1};
    UIEditorPickView view;
    GameObjectId canvas, button, text, duplicate;
    std::vector<GameObjectId> hits;
    std::optional<UIEditorOverlapChoice> result;
    bool allowed = true;
    Fixture() {
        canvas = scene.create_game_object("Canvas").id(); scene.game_object(canvas)->add_component<UICanvasComponent>();
        const auto create = [&](const char* name, GameObjectId parent) {
            const auto id = scene.create_game_object(name).id();
            scene.game_object(id)->add_component<UIRectComponent>();
            check(scene.set_game_object_parent(id, parent), "Menu fixture hierarchy failed");
            return id;
        };
        button = create("Same##name", canvas); text = create("Same##name", button); duplicate = create("Same##name", button);
        // Explicit duplicate user names, including ImGui label syntax, must never become widget identity.
        for (const auto id : {button, text, duplicate}) scene.game_object(id)->set_name("Same##name");
        hits = {text, duplicate, button}; view = {canvas, {}, {800, 600}, {800, 600}};
        selection.select(text); revision.initialize_clean(); commands.set_scope({scope.project, scope.scene, scope.generation});
    }
    void open() {
        result.reset(); check(menu.open(scope, view, {100, 100}, {100, 100}, hits, selection.change_serial(), allowed), "Menu open failed");
    }
    void frame() {
        ImGui::NewFrame(); ImGui::SetNextWindowPos({0, 0}); ImGui::SetNextWindowSize({800, 600});
        ImGui::Begin("UI menu fixture");
        auto choice = draw_ui_editor_overlap_menu(menu, scene, selection, scope, &view, hits, allowed);
        if (choice) {
            check(ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows), "Menu did not restore workspace focus");
            result = choice; selection.select(choice->target);
            interaction.synchronize(choice->scope, selection.change_serial());
            interaction.continue_from_menu(choice->view, choice->candidates, choice->screen_position, choice->target);
        }
        ImGui::End(); ImGui::Render();
    }
    void mouse(ImVec2 p, bool down) {
        auto& io = ImGui::GetIO(); io.AddMousePosEvent(p.x, p.y); io.AddMouseButtonEvent(0, down); frame();
    }
    ImGuiWindow* popup() {
        return GImGui->OpenPopupStack.empty() ? nullptr : GImGui->OpenPopupStack.back().Window;
    }
};
void native_popup() {
    ImGui::CreateContext(); auto& io = ImGui::GetIO(); io.IniFilename = nullptr; io.DisplaySize = {800, 600};
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard; // Match the real ImGuiLayer, including Escape cancellation.
    unsigned char* pixels; int width, height;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height); io.Fonts->SetTexID(1);
    EditorTheme::apply(1); i18n::set_locale(i18n::Locale::English);
    Fixture f;
    const auto original_content = f.scene.content_generation();
    const auto text = ui_editor_overlap_row(f.scene, f.selection, f.text);
    const auto duplicate = ui_editor_overlap_row(f.scene, f.selection, f.duplicate);
    check(text && duplicate && text->name == duplicate->name && text->path != duplicate->path &&
        text->selected && !duplicate->selected, "Duplicate names/path or selected marker incorrect");
    io.AddMousePosEvent(100, 100); f.frame(); f.frame(); f.open(); f.frame(); f.frame();
    check(f.popup() && f.menu.active() && f.selection.primary_id() == f.text && f.commands.undo_count() == 0 &&
        !f.revision.is_modified(), "Opening menu changed selection/Scene/history");
    auto* window = f.popup();
    const auto target_id = ImHashStr("##Object", 0, ImHashStr(f.button.value().c_str(), 0, window->ID));
    const ImVec2 low = window->Pos, size = window->Size;
    ImVec2 button_point{}; bool found = false;
    for (float y = low.y + 5; y < low.y + size.y - 5; y += 3) {
        const ImVec2 p{low.x + 30, y}; f.mouse(p, false);
        if (GImGui->HoveredId == target_id) { button_point = p; found = true; break; }
    }
    check(found, "Stable-ID menu row not reachable with real ImGui mouse input");
    f.mouse(button_point, true); f.mouse(button_point, false);
    check(f.result && f.selection.primary_id() == f.button && !f.menu.active() && f.commands.undo_count() == 0 &&
        !f.revision.is_modified() && f.scene.content_generation() == original_content,
        "Mouse menu selection changed wrong identity/history/Scene content");
    UIEditorPointerInput press; press.position = {100, 100}; press.pressed = press.down = true;
    f.interaction.update(f.view, press, f.hits, f.selection.primary_id());
    UIEditorPointerInput release; release.position = press.position; release.released = true;
    check(f.interaction.update(f.view, release, f.hits, f.selection.primary_id()).target == f.text,
        "Menu-selected Button did not wrap to following Text");
    // Menu cancel, Scope loss, permission loss and deleted objects never select a replacement.
    f.open(); f.frame(); io.AddKeyEvent(ImGuiKey_Escape, true); f.frame();
    io.AddKeyEvent(ImGuiKey_Escape, false); f.frame();
    check(!f.menu.active() && !f.result && f.selection.primary_id() == f.button, "Escape menu cancel selected something");
    f.open(); f.frame(); f.mouse({780, 580}, true); f.mouse({780, 580}, false);
    check(!f.menu.active() && !f.result && f.selection.primary_id() == f.button &&
        f.commands.undo_count() == 0 && !f.revision.is_modified() && f.scene.content_generation() == original_content,
        "Outside-click cancellation changed Scene/Selection/history");
    f.open(); f.frame(); ++f.scope.generation; f.frame();
    check(!f.menu.active() && !f.result, "Scope change retained native menu");
    f.open(); f.frame(); f.allowed = false; f.frame();
    check(!f.menu.active() && !f.result, "Permission loss retained native menu"); f.allowed = true;
    f.open(); f.frame();
    check(f.scene.remove_game_object_for_command(f.duplicate), "Delete menu candidate fixture failed");
    std::erase(f.hits, f.duplicate); f.frame();
    check(!f.menu.active() && !f.result && !ui_editor_overlap_row(f.scene, f.selection, f.duplicate), "Deleted candidate survived");
    // Many overlapping objects: bounded real popup, clipping and scrollbar, not a mock list.
    for (int i = 0; i < 200; ++i) {
        const auto id = f.scene.create_game_object("Overlap").id();
        f.scene.game_object(id)->add_component<UIRectComponent>();
        f.scene.game_object(id)->add_component<UIImageComponent>();
        check(f.scene.set_game_object_parent(id, f.canvas), "Large overlapping UI fixture parenting failed");
        f.hits.push_back(id);
    }
    f.open(); io.AddMousePosEvent(100, 100); f.frame(); f.frame();
    window = f.popup();
    check(window && window->Size.y <= EditorTheme::px(400) + 1 && window->ScrollMax.y > 0 &&
        window->Pos.y >= 0 && window->Pos.y + window->Size.y <= io.DisplaySize.y + 1,
        "Large overlap menu was not bounded/scrollable");
    const auto popup_id = window->ID;
    const ImVec2 inside{window->Pos.x + 25, window->Pos.y + window->Size.y * .5f};
    f.mouse(inside, false); io.AddMouseWheelEvent(0, -6); f.frame(); f.frame();
    check(f.popup() && f.popup()->Scroll.y > 0, "Overlap popup did not scroll");
    i18n::set_locale(i18n::Locale::ChineseSimplified); f.frame();
    check(f.popup() && f.popup()->ID == popup_id && std::string(i18n::text("Select Overlapping UI Object")) != "Select Overlapping UI Object",
        "Localization changed popup identity or lacked translation");
    f.menu.cancel(); f.frame(); ImGui::DestroyContext();
}
}
int run_ui_editor_overlap_menu_tests() {
    try {
        Log::init(std::filesystem::temp_directory_path()/"sentwin_ui_overlap_menu_logs", "SenTwinUIEditorOverlapMenuTests");
        native_popup(); return 0;
    } catch (const std::exception& e) {
        if (ImGui::GetCurrentContext()) ImGui::DestroyContext(); std::cerr << e.what() << '\n'; return 1;
    }
}
