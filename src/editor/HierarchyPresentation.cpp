#include "HierarchyPresentation.h"
#include "EditorTheme.h"
#include "EditorI18n.h"
#include "EditorIconAtlas.h"
#include <algorithm>
#include <cmath>

namespace sentwin::editor {
bool hierarchy_row_mutable(HierarchyRowKind kind) {
    return kind != HierarchyRowKind::SourceNode && kind != HierarchyRowKind::Scene;
}
const char* hierarchy_state_label(HierarchyRowState state) {
    switch(state) {
    case HierarchyRowState::Loading:return i18n::text("Loading");
    case HierarchyRowState::Missing:return i18n::text("Missing");
    case HierarchyRowState::Failed:return i18n::text("Failed");
    case HierarchyRowState::Cancelled:return i18n::text("Cancelled");
    case HierarchyRowState::Unassigned:return i18n::text("Unassigned");
    default:return "";
    }
}
float hierarchy_row_stride() {
    return std::max(EditorTheme::px(EditorTheme::metrics().hierarchy_row_height),ImGui::GetFrameHeightWithSpacing());
}
HierarchyRowGeometry hierarchy_row_geometry(int depth) {
    const auto& theme=EditorTheme::metrics();
    const float stride=hierarchy_row_stride();
    const float arrow=EditorTheme::px(theme.hierarchy_padding)+std::max(0,depth)*EditorTheme::px(theme.hierarchy_indent);
    const float icon=arrow+EditorTheme::px(theme.hierarchy_icon_size+2);
    return {stride,std::max(1.0f,stride-ImGui::GetStyle().ItemSpacing.y),arrow,icon,
        icon+EditorTheme::px(theme.hierarchy_icon_size+4)};
}
namespace {
ImU32 ink(EditorTheme::ColorToken token) { return ImGui::GetColorU32(EditorTheme::color(token)); }
void icon(ImDrawList& draw,ImVec2 p,float s,HierarchyRowKind kind) {
    using K=HierarchyRowKind;
    const auto name=kind==K::ModelInstance?"model_3d":kind==K::Camera?"components/component_camera":
        kind==K::Light?"components/component_light":kind==K::UI?"components/component_uicanvas":"";
    if (icons::draw(draw,p,s,name)) return;
    using C=EditorTheme::ColorToken;
    const auto color=ink(kind==K::ModelInstance?C::Model:kind==K::SourceNode?C::TextMuted:
        kind==K::Light?C::Warning:kind==K::Camera||kind==K::UI||kind==K::Scene?C::Info:C::Text);
    auto pt=[&](float x,float y) {return ImVec2(p.x+x*s,p.y+y*s);};
    const float line=std::max(1.0f,s/14.0f);
    // Original code-drawn glyphs. No copied Unity or third-party artwork.
    if(kind==K::Camera) {
        draw.AddRect(pt(.08f,.25f),pt(.65f,.8f),color,1,ImDrawFlags_None,line);
        const ImVec2 lens[]{pt(.65f,.4f),pt(.94f,.24f),pt(.94f,.8f),pt(.65f,.65f)};
        draw.AddPolyline(lens,4,color,ImDrawFlags_Closed,line);
    } else if(kind==K::Light) {
        draw.AddCircle(pt(.5f,.5f),s*.23f,color,12,line);
        for(int i=0;i<8;++i) {
            const float a=i*3.14159265f/4;
            draw.AddLine(pt(.5f+std::cos(a)*.32f,.5f+std::sin(a)*.32f),pt(.5f+std::cos(a)*.48f,.5f+std::sin(a)*.48f),color,line);
        }
    } else if(kind==K::UI||kind==K::Scene) {
        draw.AddRect(pt(.1f,.15f),pt(.9f,.86f),color,1,ImDrawFlags_None,line);
        draw.AddLine(pt(.1f,.36f),pt(.9f,.36f),color,line);
        if(kind==K::Scene) draw.AddLine(pt(.35f,.36f),pt(.35f,.86f),color,line);
    } else {
        const ImVec2 outline[]{pt(.5f,.05f),pt(.93f,.28f),pt(.93f,.76f),pt(.5f,.98f),pt(.07f,.76f),pt(.07f,.28f)};
        draw.AddPolyline(outline,6,color,ImDrawFlags_Closed,line);
        draw.AddLine(pt(.07f,.28f),pt(.5f,.5f),color,line);
        draw.AddLine(pt(.93f,.28f),pt(.5f,.5f),color,line);
        draw.AddLine(pt(.5f,.5f),pt(.5f,.98f),color,line);
        if(kind==K::SourceNode) {
            draw.AddRectFilled(pt(.63f,.53f),pt(1,.99f),ink(C::Surface));
            draw.AddRect(pt(.66f,.7f),pt(.98f,.98f),color,0,ImDrawFlags_None,line);
            draw.AddCircle(pt(.82f,.7f),s*.12f,color,10,line);
        }
    }
}
}
HierarchyRowResult draw_hierarchy_row(const HierarchyRowView& view) {
    const auto g=hierarchy_row_geometry(view.depth);
    HierarchyRowResult result; result.open=view.open;
    const auto min=ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##HierarchyRow",ImVec2(std::max(1.0f,ImGui::GetContentRegionAvail().x),g.height));
    result.min=ImGui::GetItemRectMin(); result.max=ImGui::GetItemRectMax();
    const bool hovered=ImGui::IsItemHovered();
    const bool focused=ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    auto* draw=ImGui::GetWindowDrawList();
    using C=EditorTheme::ColorToken;
    if(view.selected) draw->AddRectFilled(result.min,result.max,ink(focused?C::Selection:C::ControlActive));
    else if(hovered) draw->AddRectFilled(result.min,result.max,ink(C::Hover));
    const bool clicked=ImGui::IsItemClicked(ImGuiMouseButton_Left);
    result.arrow_clicked=clicked&&view.has_children&&ImGui::GetMousePos().x>=min.x+g.arrow_x&&
        ImGui::GetMousePos().x<min.x+g.icon_x;
    result.name_clicked=clicked&&!result.arrow_clicked;
    result.double_clicked=result.name_clicked&&ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    if(result.arrow_clicked) result.open=!result.open;
    const float icon_size=std::min(EditorTheme::px(EditorTheme::metrics().hierarchy_icon_size),g.height-2);
    const float mid=min.y+g.height*.5f;
    draw->PushClipRect(result.min,result.max,true);
    if(view.has_children && !(view.kind==HierarchyRowKind::ModelInstance &&
        icons::draw(*draw,{min.x+g.arrow_x,mid-icon_size*.5f},icon_size,
            view.open?"model_expand_open":"model_expand_closed"))) {
        const float x=min.x+g.arrow_x+icon_size*.4f;
        const float r=icon_size*.25f;
        if(result.open) draw->AddTriangleFilled({x-r,mid-r*.5f},{x+r,mid-r*.5f},{x,mid+r},ink(C::TextMuted));
        else draw->AddTriangleFilled({x-r*.5f,mid-r},{x+r,mid},{x-r*.5f,mid+r},ink(C::TextMuted));
    }
    if(view.icon_image.empty() || !icons::draw(*draw,{min.x+g.icon_x,mid-icon_size*.5f},icon_size,view.icon_image))
        icon(*draw,{min.x+g.icon_x,mid-icon_size*.5f},icon_size,view.kind);
    const char* badge=view.kind==HierarchyRowKind::SourceNode?i18n::text("Source Node (Read Only)"):hierarchy_state_label(view.state);
    float text_right=result.max.x-EditorTheme::px(EditorTheme::metrics().hierarchy_padding);
    if(*badge) {
        const auto size=ImGui::CalcTextSize(badge);
        const float badge_x=std::max(min.x+g.label_x,text_right-size.x);
        draw->AddText({badge_x,mid-ImGui::GetTextLineHeight()*.5f},ink(
            view.state==HierarchyRowState::Failed||view.state==HierarchyRowState::Missing?C::Warning:C::TextMuted),badge);
        text_right=badge_x-EditorTheme::px(8);
    }
    if(text_right>min.x+g.label_x) {
        draw->PushClipRect({min.x+g.label_x,result.min.y},{text_right,result.max.y},true);
        draw->AddText({min.x+g.label_x,mid-ImGui::GetTextLineHeight()*.5f},
            ink(!view.active||view.kind==HierarchyRowKind::SourceNode?C::TextMuted:C::Text),view.label);
        draw->PopClipRect();
    }
    draw->PopClipRect();
    return result;
}
}
