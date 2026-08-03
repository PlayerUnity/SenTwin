#include "EditorTheme.h"

#include <imgui.h>

namespace {

ImVec4 mix(const ImVec4& a, const ImVec4& b, float amount) {
    return ImVec4(
        a.x + (b.x - a.x) * amount,
        a.y + (b.y - a.y) * amount,
        a.z + (b.z - a.z) * amount,
        a.w + (b.w - a.w) * amount);
}

} // namespace

void EditorTheme::apply_infernux_style() {
    ImGuiStyle& style = ImGui::GetStyle();

    const ImVec4 accent(0.922f, 0.341f, 0.341f, 1.0f);
    const ImVec4 background(0.098f, 0.098f, 0.098f, 1.0f);
    const ImVec4 surface(0.125f, 0.125f, 0.125f, 1.0f);
    const ImVec4 raised(0.150f, 0.150f, 0.150f, 1.0f);
    const ImVec4 hover(0.165f, 0.165f, 0.165f, 1.0f);
    const ImVec4 text(0.812f, 0.812f, 0.812f, 1.0f);
    const ImVec4 border(0.184f, 0.184f, 0.184f, 1.0f);
    const ImVec4 transparent(0.0f, 0.0f, 0.0f, 0.0f);

    style.WindowPadding = ImVec2(6.0f, 6.0f);
    style.FramePadding = ImVec2(5.0f, 3.0f);
    style.CellPadding = ImVec2(5.0f, 3.0f);
    style.ItemSpacing = ImVec2(6.0f, 4.0f);
    style.ItemInnerSpacing = ImVec2(4.0f, 4.0f);
    style.IndentSpacing = 14.0f;
    style.ScrollbarSize = 11.0f;
    style.GrabMinSize = 9.0f;
    style.WindowRounding = 0.0f;
    style.ChildRounding = 0.0f;
    style.FrameRounding = 3.0f;
    style.PopupRounding = 3.0f;
    style.ScrollbarRounding = 3.0f;
    style.GrabRounding = 2.0f;
    style.TabRounding = 0.0f;
    style.WindowBorderSize = 1.0f;
    style.ChildBorderSize = 0.0f;
    style.PopupBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.TabBorderSize = 0.0f;

    ImVec4* colors = style.Colors;
    colors[ImGuiCol_Text] = text;
    colors[ImGuiCol_TextDisabled] = mix(text, background, 0.62f);
    colors[ImGuiCol_WindowBg] = background;
    colors[ImGuiCol_ChildBg] = surface;
    colors[ImGuiCol_PopupBg] = ImVec4(raised.x, raised.y, raised.z, 0.98f);
    colors[ImGuiCol_Border] = border;
    colors[ImGuiCol_BorderShadow] = transparent;
    colors[ImGuiCol_FrameBg] = surface;
    colors[ImGuiCol_FrameBgHovered] = mix(hover, accent, 0.12f);
    colors[ImGuiCol_FrameBgActive] = mix(surface, accent, 0.22f);
    colors[ImGuiCol_TitleBg] = background;
    colors[ImGuiCol_TitleBgActive] = background;
    colors[ImGuiCol_TitleBgCollapsed] = background;
    colors[ImGuiCol_MenuBarBg] = background;
    colors[ImGuiCol_ScrollbarBg] = transparent;
    colors[ImGuiCol_ScrollbarGrab] = mix(surface, text, 0.14f);
    colors[ImGuiCol_ScrollbarGrabHovered] = mix(surface, text, 0.26f);
    colors[ImGuiCol_ScrollbarGrabActive] = mix(surface, accent, 0.48f);
    colors[ImGuiCol_CheckMark] = accent;
    colors[ImGuiCol_SliderGrab] = mix(surface, accent, 0.75f);
    colors[ImGuiCol_SliderGrabActive] = accent;
    colors[ImGuiCol_Button] = surface;
    colors[ImGuiCol_ButtonHovered] = mix(surface, accent, 0.26f);
    colors[ImGuiCol_ButtonActive] = mix(surface, accent, 0.40f);
    colors[ImGuiCol_Header] = hover;
    colors[ImGuiCol_HeaderHovered] = mix(hover, accent, 0.28f);
    colors[ImGuiCol_HeaderActive] = mix(hover, accent, 0.42f);
    colors[ImGuiCol_Separator] = border;
    colors[ImGuiCol_SeparatorHovered] = mix(border, accent, 0.60f);
    colors[ImGuiCol_SeparatorActive] = accent;
    colors[ImGuiCol_ResizeGrip] = transparent;
    colors[ImGuiCol_ResizeGripHovered] = mix(transparent, accent, 0.30f);
    colors[ImGuiCol_ResizeGripActive] = mix(transparent, accent, 0.50f);
    colors[ImGuiCol_Tab] = background;
    colors[ImGuiCol_TabHovered] = hover;
    colors[ImGuiCol_TabSelected] = surface;
    colors[ImGuiCol_TabSelectedOverline] = accent;
    colors[ImGuiCol_TabDimmed] = background;
    colors[ImGuiCol_TabDimmedSelected] = surface;
    colors[ImGuiCol_DockingPreview] =
        ImVec4(accent.x, accent.y, accent.z, 0.25f);
    colors[ImGuiCol_DockingEmptyBg] = mix(background, ImVec4(0, 0, 0, 1), 0.4f);
    colors[ImGuiCol_NavHighlight] = transparent;
    colors[ImGuiCol_DragDropTarget] = accent;
    colors[ImGuiCol_ModalWindowDimBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.56f);
}
