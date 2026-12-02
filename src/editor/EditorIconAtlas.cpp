#define IMGUI_DEFINE_MATH_OPERATORS
#include "EditorIconAtlas.h"
#include "EditorTheme.h"

#include <algorithm>
#include <cmath>

namespace sentwin::editor::icons {

bool draw_icon_button(
    const char* id,
    EditorIcon icon,
    bool selected,
    const char* tooltip,
    const ImVec2& requested_size) {
    const ImVec2 size = requested_size.x > 0.0f
        ? requested_size
        : EditorTheme::size(20.0f, 18.0f);
    const ImVec2 top_left = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool pressed = ImGui::IsItemClicked();

    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    const auto button_color = selected ? EditorTheme::ColorToken::Selection :
        ImGui::IsItemActive() ? EditorTheme::ColorToken::ControlActive :
        hovered ? EditorTheme::ColorToken::Hover : EditorTheme::ColorToken::Control;
    const ImU32 background = ImGui::GetColorU32(EditorTheme::color(button_color));
    const ImU32 foreground = ImGui::GetColorU32(ImGuiCol_Text);
    const float rounding = ImGui::GetStyle().FrameRounding;
    draw_list->AddRectFilled(top_left, top_left + size, background, rounding);
    draw_list->AddRect(top_left, top_left + size,
        ImGui::GetColorU32(ImGuiCol_Border), rounding);

    const ImVec2 center = top_left + ImVec2(size.x * 0.5f, size.y * 0.5f);
    const char* custom_icon=icon==EditorIcon::Move?"tool_move":icon==EditorIcon::Rotate?"tool_rotate":
        icon==EditorIcon::Scale?"tool_scale":"";
    const float glyph_size=std::min(size.x,size.y)*.8f;
    if (!sentwin::editor::icons::draw(*draw_list,
        ImVec2(center.x-glyph_size*.5f,center.y-glyph_size*.5f),glyph_size,custom_icon)) switch (icon) {
    case EditorIcon::Play:
        draw_list->AddTriangleFilled(
            center + ImVec2(-4.0f, -7.0f),
            center + ImVec2(-4.0f, 7.0f),
            center + ImVec2(7.0f, 0.0f), foreground);
        break;
    case EditorIcon::Pause:
        draw_list->AddRectFilled(center + ImVec2(-6.0f, -7.0f), center + ImVec2(-2.0f, 7.0f), foreground, 1.0f);
        draw_list->AddRectFilled(center + ImVec2(2.0f, -7.0f), center + ImVec2(6.0f, 7.0f), foreground, 1.0f);
        break;
    case EditorIcon::Step:
        draw_list->AddTriangleFilled(
            center + ImVec2(-7.0f, -6.0f),
            center + ImVec2(-7.0f, 6.0f),
            center + ImVec2(3.0f, 0.0f), foreground);
        draw_list->AddRectFilled(center + ImVec2(5.0f, -7.0f), center + ImVec2(7.0f, 7.0f), foreground);
        break;
    case EditorIcon::Hand:
        draw_list->AddCircle(
            center + ImVec2(0.0f, 3.0f), 5.0f,
            foreground, 12, 2.0f);
        for (int finger = -2; finger <= 2; ++finger) {
            const float x = static_cast<float>(finger) * 2.0f;
            const float top = finger == 0 ? -8.0f :
                (std::abs(finger) == 1 ? -7.0f : -5.0f);
            draw_list->AddLine(
                center + ImVec2(x, 2.0f),
                center + ImVec2(x, top),
                foreground, 2.0f);
        }
        break;
    case EditorIcon::Move:
        draw_list->AddLine(center + ImVec2(-8.0f, 0.0f), center + ImVec2(8.0f, 0.0f), foreground, 2.0f);
        draw_list->AddLine(center + ImVec2(0.0f, -8.0f), center + ImVec2(0.0f, 8.0f), foreground, 2.0f);
        draw_list->AddTriangleFilled(center + ImVec2(8.0f, 0.0f), center + ImVec2(3.0f, -3.0f), center + ImVec2(3.0f, 3.0f), foreground);
        draw_list->AddTriangleFilled(center + ImVec2(0.0f, -8.0f), center + ImVec2(-3.0f, -3.0f), center + ImVec2(3.0f, -3.0f), foreground);
        break;
    case EditorIcon::Rotate:
        draw_list->PathArcTo(center, 8.0f, 0.45f, 5.6f, 20);
        draw_list->PathStroke(foreground, 0, 2.0f);
        draw_list->AddTriangleFilled(center + ImVec2(7.0f, -4.0f), center + ImVec2(9.0f, 2.0f), center + ImVec2(3.0f, 0.0f), foreground);
        break;
    case EditorIcon::Scale:
        draw_list->AddLine(center + ImVec2(-6.0f, 6.0f), center + ImVec2(6.0f, -6.0f), foreground, 2.0f);
        draw_list->AddRectFilled(center + ImVec2(3.0f, -9.0f), center + ImVec2(9.0f, -3.0f), foreground, 1.0f);
        draw_list->AddRect(center + ImVec2(-9.0f, 3.0f), center + ImVec2(-3.0f, 9.0f), foreground, 1.0f);
        break;
    case EditorIcon::Grid:
        for (int offset = -6; offset <= 6; offset += 6) {
            draw_list->AddLine(
                center + ImVec2(static_cast<float>(offset), -7.0f),
                center + ImVec2(static_cast<float>(offset), 7.0f),
                foreground,
                offset == 0 ? 2.0f : 1.0f);
            draw_list->AddLine(
                center + ImVec2(-7.0f, static_cast<float>(offset)),
                center + ImVec2(7.0f, static_cast<float>(offset)),
                foreground,
                offset == 0 ? 2.0f : 1.0f);
        }
        break;
    }

    if (hovered && tooltip != nullptr) {
        ImGui::SetTooltip("%s", tooltip);
    }
    return pressed;
}

} // namespace sentwin::editor::icons
