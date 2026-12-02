#pragma once

#include "EditorTheme.h"
#include "EditorIconAtlas.h"
#include "../core/EditorAssetIcons.h"
#include <cmath>

// Original vector artwork: familiar file-explorer silhouettes, no Shell assets,
// disk access, texture allocations or extra interactive items.
inline void draw_project_asset_icon(ImDrawList& draw, ImVec2 origin, float box,
                                    sentwin::core::EditorAssetIcon icon) {
    if (!std::isfinite(box) || box <= 0 ||
        !std::isfinite(origin.x) || !std::isfinite(origin.y)) return;
    using sentwin::core::EditorAssetIcon;
    const auto image = icon == EditorAssetIcon::Script ? "script_c#" :
        icon == EditorAssetIcon::Shader ? "shader_frag" :
        icon == EditorAssetIcon::Text ? "readme" :
        sentwin::core::editor_asset_icon(icon).name;
    if (sentwin::editor::icons::draw(draw, origin, box, image)) return;
    using EditorTheme::ColorToken;
    const auto point = [&](float x, float y) {
        return ImVec2(origin.x + x * box, origin.y + y * box);
    };
    const auto ink = [](ColorToken token) {
        return ImGui::GetColorU32(EditorTheme::color(token));
    };
    const float line = std::max(1.f, box / 48.f);
    if (icon == EditorAssetIcon::Folder) {
        const auto style = EditorTheme::project_icon_style();
        draw.AddRectFilled(point(.08f,.22f), point(.46f,.40f),
            ImGui::GetColorU32(style.folder_back), box * .04f);
        draw.AddRectFilled(point(.08f,.30f), point(.92f,.80f),
            ImGui::GetColorU32(style.folder_back), box * .04f);
        draw.AddRectFilled(point(.12f,.36f), point(.94f,.82f),
            ImGui::GetColorU32(style.folder_front), box * .04f);
        draw.AddLine(point(.16f,.39f),point(.90f,.39f),
            ImGui::GetColorU32(style.folder_highlight),line);
        return;
    }
    ColorToken token = ColorToken::TextMuted;
    switch (icon) {
    case EditorAssetIcon::Model: token = ColorToken::Model; break;
    case EditorAssetIcon::Material: token = ColorToken::Material; break;
    case EditorAssetIcon::Texture: token = ColorToken::Texture; break;
    case EditorAssetIcon::Scene: case EditorAssetIcon::Prefab:
        token = ColorToken::Scene; break;
    default: break;
    }
    const auto style = EditorTheme::project_icon_style();
    const ImVec2 paper[]{point(.24f,.12f),point(.62f,.12f),point(.80f,.30f),
        point(.80f,.88f),point(.24f,.88f)};
    draw.AddConvexPolyFilled(paper,5,ImGui::GetColorU32(style.file_surface));
    draw.AddPolyline(paper,5,ink(token),ImDrawFlags_Closed,line);
    draw.AddTriangleFilled(point(.62f,.12f),point(.62f,.30f),point(.80f,.30f),ink(token));
    if (icon == EditorAssetIcon::Material) {
        draw.AddCircleFilled(point(.52f,.59f),box * .14f,ink(token),20);
    } else if (icon == EditorAssetIcon::Texture) {
        draw.AddRect(point(.33f,.43f),point(.71f,.74f),ink(token),0,0,line);
        draw.AddTriangleFilled(point(.35f,.71f),point(.49f,.52f),point(.67f,.71f),ink(token));
        draw.AddCircleFilled(point(.64f,.49f),box * .035f,ink(token),8);
    } else {
        for (int row=0; row<3; ++row)
            draw.AddLine(point(.35f,.48f + row*.11f),point(.69f,.48f + row*.11f),ink(token),line);
    }
}
