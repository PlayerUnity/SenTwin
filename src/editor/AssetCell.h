#pragma once
#include "EditorTheme.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
using EditorTheme::ColorToken;

template<class Measure>
std::string asset_cell_ellipsize(std::string text, float width, Measure measure) {
    if (!std::isfinite(width) || width <= 0) return {};
    if (measure(text) <= width) return text;
    if (measure(std::string("...")) > width) return {};
    while (!text.empty() && measure(text + "...") > width) {
        auto i = text.size() - 1;
        while (i && (static_cast<unsigned char>(text[i]) & 0xc0) == 0x80) --i;
        text.resize(i);
    }
    return text + "...";
}
inline std::pair<float,float> asset_cell_image_fit(float w, float h, float box) {
    if (!std::isfinite(w) || !std::isfinite(h) || !std::isfinite(box) || w <= 0 || h <= 0 || box <= 0) return {};
    const float scale = box / std::max(w,h);
    return {w*scale,h*scale};
}
struct AssetCellInput {
    std::string name, relative_path, state, placeholder;
    std::string display_name;
    ImTextureID texture = 0;
    float image_width = 1, image_height = 1;
    bool selected = false, disabled = false, failed = false;
    bool renaming = false;
};
// Only this Selectable owns input; image and name are non-interactive draw commands.
inline bool draw_asset_cell(const AssetCellInput& input, const AssetGridLayout& layout) {
    const auto min = ImGui::GetCursorScreenPos();
    const auto color = [](ColorToken token) { return ImGui::GetColorU32(EditorTheme::color(token)); };
    const auto style = EditorTheme::project_style();
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0,0,0,0));
    ImGui::BeginDisabled(input.disabled);
    const bool clicked = ImGui::Selectable("##AssetCell", input.selected, ImGuiSelectableFlags_AllowDoubleClick,
        ImVec2(float(layout.cell_width),float(layout.cell_height)));
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    const bool focused = ImGui::IsItemFocused();
    auto* draw = ImGui::GetWindowDrawList();
    const float box = float(layout.thumbnail_size);
    const ImVec2 a(min.x+float(layout.padding_x), min.y+float(layout.padding_y));
    const ImVec2 b(a.x+box,a.y+box);
    if (hovered) draw->AddRectFilled(a,b,ImGui::GetColorU32(style.hover),style.rounding);
    if (input.selected) draw->AddRectFilled(a,b,ImGui::GetColorU32(style.selection),style.rounding);
    if (input.texture) {
        const auto [w,h] = asset_cell_image_fit(input.image_width,input.image_height,box);
        const ImVec2 p(a.x+(box-w)*.5f,a.y+(box-h)*.5f);
        draw->AddImage(input.texture,p,ImVec2(p.x+w,p.y+h),ImVec2(0,0),ImVec2(1,1),ImGui::GetColorU32(ImVec4(1,1,1,1)));
    } else {
        const auto size = ImGui::CalcTextSize(input.placeholder.c_str());
        draw->AddText(ImVec2(a.x+(box-size.x)*.5f,a.y+(box-size.y)*.5f),
            input.failed ? color(ColorToken::Warning) : ImGui::GetColorU32(style.placeholder),input.placeholder.c_str());
    }
    if (hovered) draw->AddRectFilled(a,b,ImGui::GetColorU32(style.hover_tint),style.rounding);
    if (input.selected) {
        draw->PushClipRect(ImVec2(a.x-style.outline_inset-style.outline_width,a.y-style.outline_inset-style.outline_width),
            ImVec2(b.x+style.outline_inset+style.outline_width,b.y+style.outline_inset+style.outline_width),false);
        draw->AddRect(ImVec2(a.x-style.outline_inset,a.y-style.outline_inset),
            ImVec2(b.x+style.outline_inset,b.y+style.outline_inset),ImGui::GetColorU32(style.accent),style.rounding,0,style.outline_width);
        draw->PopClipRect();
    }
    const auto name = asset_cell_ellipsize(input.display_name.empty() ? input.name : input.display_name,box,[](const std::string& s) { return ImGui::CalcTextSize(s.c_str()).x; });
    const auto size = ImGui::CalcTextSize(name.c_str());
    const ImVec2 na(a.x,b.y), nb(b.x,b.y+float(layout.name_height));
    draw->PushClipRect(na,nb,true);
    if (!input.renaming) draw->AddText(ImVec2(na.x+(box-size.x)*.5f,na.y+std::max(0.f,(float(layout.name_height)-size.y)*.5f)),ImGui::GetColorU32(style.text),name.c_str());
    draw->PopClipRect();
    if (focused) draw->AddRect(min,ImVec2(min.x+float(layout.cell_width),min.y+float(layout.cell_height)),ImGui::GetColorU32(style.accent));
    if (hovered) ImGui::SetTooltip("%s\n%s\n%s",input.name.c_str(),input.relative_path.c_str(),input.state.c_str());
    ImGui::EndDisabled();
    ImGui::PopStyleColor(3);
    return clicked;
}
