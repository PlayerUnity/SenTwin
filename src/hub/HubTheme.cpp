#include "HubTheme.h"

#include <algorithm>

namespace nexus::hub {

float HubTheme::dpi_scale_ = 1.0f;
bool HubTheme::dark_ = true;

void HubTheme::apply(float dpi_scale, bool dark) {
    dpi_scale_ = std::clamp(dpi_scale, 1.0f, 2.5f);
    dark_ = dark;
    ImGuiStyle& style = ImGui::GetStyle();
    style = ImGuiStyle{};
    style.WindowPadding = {px(16.0f), px(14.0f)};
    style.FramePadding = {px(10.0f), px(7.0f)};
    style.ItemSpacing = {px(10.0f), px(8.0f)};
    style.ItemInnerSpacing = {px(6.0f), px(4.0f)};
    style.WindowRounding = px(10.0f);
    style.ChildRounding = px(10.0f);
    style.FrameRounding = px(8.0f);
    style.PopupRounding = px(6.0f);
    style.ScrollbarRounding = px(8.0f);
    style.GrabRounding = px(4.0f);
    style.WindowBorderSize = 0.0f;
    style.ChildBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.ScrollbarSize = px(12.0f);

    auto& colors = style.Colors;
    if (!dark) {
        ImGui::StyleColorsLight(&style);
        colors[ImGuiCol_WindowBg] = {0.91f, 0.925f, 0.945f, 1.0f};
        colors[ImGuiCol_ChildBg] = {0.96f, 0.97f, 0.985f, 1.0f};
        colors[ImGuiCol_PopupBg] = {0.98f, 0.985f, 0.995f, 0.99f};
        colors[ImGuiCol_Border] = {0.69f, 0.73f, 0.79f, 1.0f};
        colors[ImGuiCol_FrameBg] = {0.84f, 0.87f, 0.91f, 1.0f};
        colors[ImGuiCol_Button] = {0.82f, 0.85f, 0.90f, 1.0f};
        colors[ImGuiCol_ButtonHovered] = {0.70f, 0.79f, 0.90f, 1.0f};
        colors[ImGuiCol_ButtonActive] = {0.15f, 0.43f, 0.78f, 1.0f};
        colors[ImGuiCol_Header] = {0.20f, 0.48f, 0.82f, 1.0f};
        colors[ImGuiCol_HeaderHovered] = {0.25f, 0.55f, 0.91f, 1.0f};
        colors[ImGuiCol_HeaderActive] = {0.12f, 0.40f, 0.76f, 1.0f};
        colors[ImGuiCol_CheckMark] = {0.10f, 0.39f, 0.78f, 1.0f};
        return;
    }
    colors[ImGuiCol_Text] = {0.88f, 0.89f, 0.91f, 1.0f};
    colors[ImGuiCol_TextDisabled] = {0.52f, 0.54f, 0.58f, 1.0f};
    colors[ImGuiCol_WindowBg] = {0.018f, 0.047f, 0.086f, 1.0f};
    colors[ImGuiCol_ChildBg] = {0.040f, 0.073f, 0.116f, 1.0f};
    colors[ImGuiCol_PopupBg] = {0.045f, 0.078f, 0.12f, 0.99f};
    colors[ImGuiCol_Border] = {0.12f, 0.19f, 0.27f, 1.0f};
    colors[ImGuiCol_FrameBg] = {0.065f, 0.10f, 0.15f, 1.0f};
    colors[ImGuiCol_FrameBgHovered] = {0.09f, 0.15f, 0.22f, 1.0f};
    colors[ImGuiCol_FrameBgActive] = {0.11f, 0.21f, 0.33f, 1.0f};
    colors[ImGuiCol_Button] = {0.065f, 0.105f, 0.16f, 1.0f};
    colors[ImGuiCol_ButtonHovered] = {0.10f, 0.20f, 0.31f, 1.0f};
    colors[ImGuiCol_ButtonActive] = {0.025f, 0.36f, 0.78f, 1.0f};
    colors[ImGuiCol_Header] = {0.035f, 0.29f, 0.67f, 1.0f};
    colors[ImGuiCol_HeaderHovered] = {0.04f, 0.38f, 0.85f, 1.0f};
    colors[ImGuiCol_HeaderActive] = {0.05f, 0.43f, 0.94f, 1.0f};
    colors[ImGuiCol_Separator] = {0.18f, 0.20f, 0.23f, 1.0f};
    colors[ImGuiCol_TableHeaderBg] = {0.12f, 0.13f, 0.15f, 1.0f};
    colors[ImGuiCol_TableRowBg] = {0.09f, 0.10f, 0.115f, 1.0f};
    colors[ImGuiCol_TableRowBgAlt] = {0.105f, 0.115f, 0.13f, 1.0f};
    colors[ImGuiCol_CheckMark] = {0.28f, 0.62f, 0.96f, 1.0f};
    colors[ImGuiCol_ScrollbarBg] = {0.07f, 0.075f, 0.085f, 1.0f};
    colors[ImGuiCol_ScrollbarGrab] = {0.25f, 0.27f, 0.31f, 1.0f};
    colors[ImGuiCol_NavHighlight] = {0.28f, 0.62f, 0.96f, 1.0f};
}

} // namespace nexus::hub
