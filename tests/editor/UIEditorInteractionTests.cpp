#include "editor/UIEditorInteraction.h"
#include "editor/EditorSelection.h"
#include "editor/UIEditorOverlapMenu.h"
#include <iostream>
#include <stdexcept>
#include <array>
#include <imgui.h>

using namespace sentwin::editor;
using sentwin::runtime::ui::UiVec2;
namespace {
void check(bool value, const char* why) { if (!value) throw std::runtime_error(why); }
const GameObjectId text("text"), button("button"), other("other");
struct Fixture {
    EditorSelection selection;
    UIEditorInteraction state;
    UIEditorPickScope scope{"project", "scene", 1, false};
    UIEditorPickView view{GameObjectId("canvas"), {40, 60}, {800, 600}, {1280, 720}, 1, 1};
    std::vector<GameObjectId> candidates{text, button, other};
    UIEditorPointerIntent step(UIEditorPointerInput input) {
        state.synchronize(scope, selection.change_serial());
        auto out = state.update(view, input, candidates, selection.primary_id());
        switch (out.selection) {
        case UIEditorSelectionIntent::Replace: selection.select(out.target); break;
        case UIEditorSelectionIntent::Toggle: selection.toggle(out.target); break;
        case UIEditorSelectionIntent::Add: selection.select(out.target, true); break;
        case UIEditorSelectionIntent::Clear: selection.clear(); break;
        default: return out;
        }
        state.acknowledge_selection(selection.change_serial());
        return out;
    }
    UIEditorPointerIntent press(UiVec2 p = {100, 100}, int handle = -1, bool ctrl = false, bool shift = false) {
        UIEditorPointerInput in; in.position = p; in.pressed = in.down = true;
        in.resize_handle = handle; in.control = ctrl; in.shift = shift; return step(in);
    }
    UIEditorPointerIntent release(UiVec2 p = {100, 100}) {
        UIEditorPointerInput in; in.position = p; in.released = true; return step(in);
    }
    UIEditorPointerIntent click(UiVec2 p = {100, 100}, bool ctrl = false, bool shift = false) {
        const auto down = press(p, -1, ctrl, shift);
        check(down.selection == UIEditorSelectionIntent::None && !down.begin_drag, "Press must not select or create edit work");
        return release(p);
    }
};
void cycles() {
    Fixture f;
    for (const auto& expected : {text, button, other, text, button})
        check(f.click().target == expected && f.selection.primary_id() == expected, "Text/Button/other wraparound failed");
    // No clock/frame counter: intervening redraws cannot expire the cycle.
    for (int frame = 0; frame < 100; ++frame) { UIEditorPointerInput in; in.position = {100, 100}; f.step(in); }
    check(f.click({102, 100}).target == other, "Small logical-pixel movement or repaint reset cycle");
    check(f.click({120, 100}).target == text, "Different point failed to reset cycle");
    f.selection.select(button); // Hierarchy, including changing away and back before next UI frame.
    f.selection.select(text);
    check(f.click({120, 100}).target == text, "External Selection was mistaken for our own write");
    check(f.click({120, 100}).target == button, "Own Selection acknowledgment failed");
    f.candidates = {text, other};
    check(f.click({120, 100}).target == text, "Deleted candidate failed to reset cycle");
    f.candidates = {text, button, other};
    check(f.click({120, 100}).target == text, "Added candidate failed to reset cycle");
    f.candidates = {other, text, button};
    check(f.click({120, 100}).target == other, "Reordered candidates failed to reset cycle");
    f.candidates.clear(); check(f.click({120, 100}).selection == UIEditorSelectionIntent::Clear && f.selection.empty(), "Blank click failed");
    f.candidates = {text, button}; check(f.click({120, 100}).target == text, "Blank click retained cycle");
    f.press({120, 100}); UIEditorPointerInput slight; slight.position = {125, 100}; slight.down = true;
    f.step(slight);
    check(f.release({120, 100}).target == text, "Moving away and back retained the old cycle");
    f.press({120, 100}); f.candidates = {button}; slight.position = {120, 100}; f.step(slight);
    f.candidates = {text, button};
    check(f.release({120, 100}).target == text, "Transient candidate change retained the old cycle");
    f.press({120, 100}); f.candidates = {button};
    check(f.release({120, 100}).selection == UIEditorSelectionIntent::None, "Deleted press target was selected on release");
}
void scope_and_modifiers() {
    Fixture f;
    f.click(); f.scope.scene = "new-scene"; check(f.click().target == text, "Scene isolation failed");
    f.scope.project = "new-project"; check(f.click().target == text, "Project isolation failed");
    ++f.scope.generation; check(f.click().target == text, "Generation isolation failed");
    f.scope.playing = true; check(f.click().target == text, "Enter Play failed to reset");
    f.scope.playing = false; check(f.click().target == text, "Stop failed to reset");
    f.view.zoom = 2; check(f.click().target == text, "View transform failed to reset");
    f.view.origin.x += 50; check(f.click().target == text, "Viewport movement failed to reset");
    f.click({}, true); check(!f.selection.contains(text), "Ctrl did not toggle through authoritative Selection");
    check(f.click().target == text, "Ctrl advanced normal cycle");
    f.selection.select(button); f.click({100, 100}, false, true);
    check(f.selection.contains(button) && f.selection.contains(text), "Shift did not preserve existing selection");
    check(f.click().target == text, "Shift advanced normal cycle");
    for (float dpi : {1.f, 1.5f, 2.f}) {
        f.state.reset(); f.view.dpi = dpi;
        f.click({100, 100});
        check(f.click({100 + 3 * dpi / dpi, 100}).target == button, "Logical DPI tolerance changed");
    }
}
void gestures() {
    Fixture f;
    f.selection.select(button);
    f.press(); UIEditorPointerInput move; move.position = {110, 100}; move.down = true;
    const auto drag = f.step(move);
    check(drag.begin_drag && drag.target == button && drag.press_position == UiVec2{100, 100}, "Text stole selected Button drag");
    f.candidates = {other}; move.position = {150, 100};
    check(!f.step(move).begin_drag && f.state.dragging(), "Drag switched target or restarted");
    check(f.release({150, 100}).selection == UIEditorSelectionIntent::None && !f.state.pending(), "Drag release advanced selection");
    f.candidates = {text, button}; f.selection.select(text); f.press();
    check(f.step(move).target == text, "Text cannot be dragged independently"); f.release(move.position);
    f.selection.select(other); f.press();
    check(f.step(move).target == text && f.selection.primary_id() == text, "Unselected candidate drag must use first hit"); f.release(move.position);
    f.selection.select(button); f.press({100, 100}, 7);
    check(f.release().selection == UIEditorSelectionIntent::None, "Resize click entered cycling");
    f.press({100, 100}, 7); const auto resize = f.step(move);
    check(resize.begin_drag && resize.target == button && resize.resize_handle == 7, "Resize handle lost priority to Text"); f.release(move.position);
    f.press(); f.selection.select(other);
    check(!f.step(move).begin_drag && !f.state.pending(), "External selection failed to cancel pending gesture");
    f.press(); ++f.scope.generation;
    check(!f.step(move).begin_drag, "Old scene press started a drag");
    f.press({100, 100}, -1, true);
    check(!f.step(move).begin_drag && f.release(move.position).selection == UIEditorSelectionIntent::None, "Modified drag moved UI");
    f.press(); move.enabled = false; f.step(move);
    check(!f.state.pending(), "Focus/capture loss retained gesture");
    f.press(); UIEditorPointerInput below; below.position = {103, 100}; below.down = true;
    check(!f.step(below).begin_drag, "Sub-threshold motion created command work");
    check(f.release({103, 100}).target == text, "Small movement failed to produce exactly one click");
    f.press(); UIEditorPointerInput outside; outside.position = {110, 100}; outside.down = true; outside.click_allowed = false;
    check(f.step(outside).begin_drag, "Pending capture could not start drag outside the hit area"); f.release(outside.position);
    f.press(); outside.position = {101, 100}; outside.down = false; outside.released = true;
    check(f.step(outside).selection == UIEditorSelectionIntent::None, "Release outside workspace became a click");
}
void imgui_pointer_events() {
    // Real ImGui mouse classification, not a full Editor/Vulkan window test.
    Fixture f;
    ImGui::CreateContext(); auto& io = ImGui::GetIO(); io.IniFilename = nullptr;
    io.DisplaySize = {800, 600}; io.DeltaTime = 1.f / 60;
    unsigned char* pixels; int width, height;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height); io.Fonts->SetTexID(1);
    bool saw_double = false;
    const auto frame = [&](float x, bool down) {
        io.AddMousePosEvent(x, 100); io.AddMouseButtonEvent(0, down);
        ImGui::NewFrame(); ImGui::SetNextWindowPos({0, 0}); ImGui::SetNextWindowSize({800, 600});
        ImGui::Begin("Pointer fixture"); ImGui::InvisibleButton("workspace", {700, 500});
        UIEditorPointerInput input;
        input.position = {io.MousePos.x, io.MousePos.y}; input.pressed = ImGui::IsMouseClicked(0);
        input.down = ImGui::IsMouseDown(0); input.released = ImGui::IsMouseReleased(0);
        input.crossed_drag_threshold = ImGui::IsMouseDragging(0); input.drag_threshold = io.MouseDragThreshold;
        saw_double |= ImGui::IsMouseDoubleClicked(0);
        const auto intent = f.step(input);
        ImGui::End(); ImGui::Render(); return intent;
    };
    frame(100, false); frame(100, false);
    check(frame(100, true).selection == UIEditorSelectionIntent::None, "ImGui down selected early");
    check(frame(100, false).target == text, "ImGui click did not select first hit");
    frame(100, true);
    check(frame(100, false).target == button && saw_double, "Double-click conflicted with ordinary cycle");
    frame(100, true);
    check(frame(102, true).begin_drag == false, "ImGui sub-threshold movement began edit");
    const auto start = frame(112, true);
    check(start.begin_drag && start.target == button, "ImGui threshold did not lock selected Button");
    check(frame(140, true).begin_drag == false && frame(140, false).selection == UIEditorSelectionIntent::None,
        "ImGui drag repeated or released as a click");
    ImGui::DestroyContext();
}
void overlap_menu_policy() {
    Fixture f;
    UIEditorOverlapMenu menu;
    check(ui_editor_overlap_shortcut(true, false, false, false) &&
        !ui_editor_overlap_shortcut(false, false, false, false) &&
        !ui_editor_overlap_shortcut(true, true, false, false) &&
        !ui_editor_overlap_shortcut(true, false, true, false) &&
        !ui_editor_overlap_shortcut(true, false, false, true), "Right-click shortcut conflict");
    const auto open = [&] { return menu.open(f.scope, f.view, {60, 40}, {100, 100},
        f.candidates, f.selection.change_serial(), true); };
    check(!menu.open(f.scope, f.view, {}, {}, {}, 0, true), "Empty menu opened");
    check(open(), "Candidate menu failed to open");
    check(!menu.confirm(GameObjectId("unhit-parent"), f.scope, &f.view, f.candidates, 0, true), "Menu appended an unhit parent");
    check(open(), "Menu failed to reopen");
    auto wrong_scope = f.scope; ++wrong_scope.generation;
    check(!menu.validate(wrong_scope, &f.view, f.candidates, 0, true), "Old scope survived in menu");
    for (int kind = 0; kind < 3; ++kind) {
        check(open(), "Menu reopen failed"); auto changed = f.scope;
        if (kind == 0) changed.project = "other-project";
        if (kind == 1) changed.scene = "other-scene";
        if (kind == 2) changed.playing = true;
        check(!menu.validate(changed, &f.view, f.candidates, 0, true), "Project/Scene/Play menu isolation failed");
    }
    check(open(), "Menu reopen failed"); auto moved_view = f.view; moved_view.origin.x += 10;
    check(!menu.validate(f.scope, &moved_view, f.candidates, 0, true), "Moved viewport retained menu");
    check(open(), "Menu reopen failed");
    const std::array reduced{text, button};
    check(!menu.confirm(button, f.scope, &f.view, reduced, 0, true), "Candidate deletion was ignored");
    check(open(), "Menu reopen failed");
    check(!menu.confirm(button, f.scope, &f.view, f.candidates, 0, false), "Lost permission still selected");
    check(open(), "Menu reopen failed");
    f.selection.select(text);
    check(!menu.validate(f.scope, &f.view, f.candidates, f.selection.change_serial(), true), "External selection failed to invalidate menu");
    check(open(), "Menu reopen failed");
    const auto choice = menu.confirm(button, f.scope, &f.view, f.candidates, f.selection.change_serial(), true);
    check(choice && choice->candidates == f.candidates && choice->target == button && !menu.active(), "Menu choice identity mismatch");
    f.selection.select(choice->target);
    f.state.synchronize(choice->scope, f.selection.change_serial());
    check(f.state.continue_from_menu(choice->view, choice->candidates, choice->screen_position, choice->target), "Menu continuation failed");
    UIEditorPointerInput idle; idle.position = {400, 400}; f.step(idle); // Moving from popup back to origin is not an ordinary click.
    check(f.click().target == other, "Menu selection did not resume at the following candidate");
    f.state.continue_from_menu(f.view, f.candidates, {100, 100}, button);
    check(f.click({200, 100}).target == text, "Different-position click used stale menu index");
    f.state.continue_from_menu(f.view, f.candidates, {100, 100}, button);
    f.candidates = {other, button, text};
    check(f.click().target == other, "Changed candidate order used stale menu index");
    check(open(), "Menu reopen failed"); menu.cancel();
    check(!menu.confirm(other, f.scope, &f.view, f.candidates, f.selection.change_serial(), true), "Cancelled menu submitted later");
}
}
int main() {
    try { cycles(); scope_and_modifiers(); gestures(); imgui_pointer_events(); overlap_menu_policy(); return 0; }
    catch (const std::exception& e) { if (ImGui::GetCurrentContext()) ImGui::DestroyContext(); std::cerr << e.what() << '\n'; return 1; }
}
