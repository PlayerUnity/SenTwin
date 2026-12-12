#pragma once
#include "AssetCellPreview.h"
#include "EditorTheme.h"
#include "ProjectAssetIcon.h"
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
    std::string name, relative_path, state;
    std::string display_name;
    std::string icon_image;
    ImTextureID texture = 0;
    sentwin::core::EditorAssetIcon icon = sentwin::core::EditorAssetIcon::File;
    float image_width = 1, image_height = 1;
    AssetCellBadge badge = AssetCellBadge::None;
    bool selected = false, disabled = false;
    bool renaming = false;
    bool list_view = false;
};

inline void draw_asset_cell_badge(ImDrawList& draw, ImVec2 center, float size, AssetCellBadge badge) {
    if (badge == AssetCellBadge::None || size < 3.0f) return;
    const auto color = [](ColorToken token) { return ImGui::GetColorU32(EditorTheme::color(token)); };
    const float radius = size * 0.5f;
    const float line = EditorTheme::px(1.0f);
    draw.AddCircleFilled(center, radius, color(ColorToken::Control), 16);
    switch (badge) {
    case AssetCellBadge::Loading:
        draw.PathArcTo(center, radius * 0.57f, 0.4f, 5.4f, 12);
        draw.PathStroke(color(ColorToken::Info), 0, line);
        break;
    case AssetCellBadge::Missing:
        draw.AddTriangleFilled({center.x, center.y - radius * 0.68f},
            {center.x - radius * 0.62f, center.y + radius * 0.45f},
            {center.x + radius * 0.62f, center.y + radius * 0.45f}, color(ColorToken::Warning));
        break;
    case AssetCellBadge::Failed: {
        const auto ink = color(ColorToken::Error);
        draw.AddLine({center.x, center.y - radius * 0.62f}, {center.x, center.y + radius * 0.03f}, ink, line + line * 0.5f);
        draw.AddCircleFilled({center.x, center.y + radius * 0.43f}, line * 0.65f, ink, 8);
        break;
    }
    case AssetCellBadge::None:
        break;
    }
}

// Only this Selectable owns input; image and name are non-interactive draw commands.
inline bool draw_asset_cell(const AssetCellInput& input, const AssetGridLayout& layout) {
    const auto min = ImGui::GetCursorScreenPos();
    const auto style = EditorTheme::project_style();
    const float width = float(layout.cell_width);
    const float height = float(layout.cell_height);
    const ImVec2 max(min.x + width, min.y + height);
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_NavHighlight, ImVec4(0,0,0,0));
    ImGui::BeginDisabled(input.disabled);
    const bool clicked = ImGui::Selectable("##AssetCell", input.selected, ImGuiSelectableFlags_AllowDoubleClick,
        {width, height});
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    const bool focused = ImGui::IsItemFocused();
    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(min, max, true);
    const float inset = std::min(style.cell_inset, std::min(width, height) * 0.25f);
    const ImVec2 surface_min(min.x + inset, min.y + inset);
    const ImVec2 surface_max(max.x - inset, max.y - inset);
    if (input.selected || hovered) {
        const auto fill = input.selected ? style.selection : style.hover;
        draw->AddRectFilled(surface_min, surface_max, ImGui::GetColorU32(fill), style.rounding);
    }

    const float box = float(layout.thumbnail_size);
    const ImVec2 a(min.x+float(layout.padding_x), min.y+float(layout.padding_y));
    const ImVec2 b(a.x+box,a.y+box);
    if (input.texture) {
        const auto [w,h] = asset_cell_image_fit(input.image_width,input.image_height,box);
        const ImVec2 p(a.x+(box-w)*.5f,a.y+(box-h)*.5f);
        draw->AddImage(input.texture,p,ImVec2(p.x+w,p.y+h),ImVec2(0,0),ImVec2(1,1),ImGui::GetColorU32(ImVec4(1,1,1,1)));
    } else {
        if (input.icon_image.empty() || !sentwin::editor::icons::draw(*draw,a,box,input.icon_image))
            draw_project_asset_icon(*draw,a,box,input.icon);
    }
    if (hovered)
        draw->AddRectFilled(surface_min, surface_max, ImGui::GetColorU32(style.hover_tint), style.rounding);

    const float badge_size = std::min(style.badge_size, box * 0.60f);
    const float badge_radius = badge_size * 0.5f;
    const float list_label_x = b.x + 8.0f;
    const bool trailing_badge = input.list_view &&
        surface_max.x - list_label_x >= badge_size + style.badge_inset * 2.0f;
    if (trailing_badge) {
        draw_asset_cell_badge(*draw, {surface_max.x - style.badge_inset - badge_radius, min.y + height * 0.5f},
            badge_size, input.badge);
    } else {
        const float badge_offset = badge_radius + std::min(style.badge_inset, box * 0.10f);
        draw_asset_cell_badge(*draw, {b.x - badge_offset, b.y - badge_offset}, badge_size, input.badge);
    }
    const float label_right = trailing_badge
        ? surface_max.x - badge_size - style.badge_inset * 2.0f : surface_max.x;
    const float name_width = input.list_view ? std::max(0.0f, label_right - list_label_x) : box;
    const auto name = asset_cell_ellipsize(input.display_name.empty() ? input.name : input.display_name,name_width,[](const std::string& s) { return ImGui::CalcTextSize(s.c_str()).x; });
    const auto size = ImGui::CalcTextSize(name.c_str());
    const ImVec2 na(input.list_view ? list_label_x : a.x, input.list_view ? a.y : b.y),
        nb(input.list_view ? na.x + name_width : b.x, input.list_view ? max.y : b.y + float(layout.name_height));
    draw->PushClipRect(na,nb,true);
    if (!input.renaming) draw->AddText(ImVec2(input.list_view?na.x:na.x+(box-size.x)*.5f,
        na.y+std::max(0.f,((input.list_view?float(layout.cell_height):float(layout.name_height))-size.y)*.5f)),ImGui::GetColorU32(style.text),name.c_str());
    draw->PopClipRect();
    if (focused && !input.disabled)
        draw->AddRect(surface_min, surface_max, ImGui::GetColorU32(style.accent), style.rounding, 0, style.outline_width);
    draw->PopClipRect();
    if (ImGui::BeginItemTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + EditorTheme::metrics().picker_width);
        ImGui::TextUnformatted(input.name.c_str());
        if (!input.relative_path.empty()) ImGui::TextUnformatted(input.relative_path.c_str());
        if (!input.state.empty()) ImGui::TextUnformatted(input.state.c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
    ImGui::EndDisabled();
    ImGui::PopStyleColor(4);
    return clicked;
}
