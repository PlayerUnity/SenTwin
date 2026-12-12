#include "UIComponentDrawers.h"
#include "EditorTheme.h"
#include "InspectorResourceSlot.h"
#include "EditorI18n.h"
#include "ProjectDragPayloads.h"
#include <imgui.h>
#include <algorithm>
#include <cstring>
#include <utility>

namespace sentwin::editor {
namespace {
using namespace sentwin::scene;
using namespace sentwin::runtime::ui;
template<size_t N> struct Fields {
    const InspectorPropertyTarget& target;std::array<InspectorPropertyEdit,N> edits;size_t count=0;
    void put(ComponentPropertyId id,ComponentPropertyValue value,bool changed,bool discrete=false){edits[count++]=capture_inspector_property_item(target,id,std::move(value),changed,discrete);}
    void boolean(const char* label,ComponentPropertyId id,bool value){const bool changed=ImGui::Checkbox(label,&value);put(id,value,changed);}
    void scalar(const char* label,ComponentPropertyId id,float value,float speed,float min,float max){const bool changed=ImGui::DragFloat(label,&value,speed,min,max);put(id,value,changed);}
    void vector(const char* label,ComponentPropertyId id,UiVec2 value,float speed,float min,float max){float v[]{value.x,value.y};const bool changed=ImGui::DragFloat2(label,v,speed,min,max);put(id,glm::vec2(v[0],v[1]),changed);}
    void color(const char* label,ComponentPropertyId id,UiColor value){float c[]{value.r,value.g,value.b,value.a};const bool changed=ImGui::ColorEdit4(label,c);put(id,glm::vec4(c[0],c[1],c[2],c[3]),changed);}
    void enumeration(const char* label,ComponentPropertyId id,ComponentPropertyEnumType type,int value,const char* options){const bool changed=ImGui::Combo(label,&value,options);put(id,ComponentPropertyEnumValue{type,value},changed,true);}
};
void accept_ui_resource_drop(InspectorResourceAction& result){
    if(ImGui::BeginDragDropTarget()){
        if(const auto* p=ImGui::AcceptDragDropPayload(project_drag_payload::asset))if(p->Data&&p->DataSize>1)
            result={InspectorResourceAction::Kind::Drop,std::vector<char>(static_cast<const char*>(p->Data),static_cast<const char*>(p->Data)+p->DataSize)};
        ImGui::EndDragDropTarget();
    }
}
}
std::array<InspectorPropertyEdit,10> draw_ui_canvas_fields(const InspectorPropertyTarget& target,sentwin::runtime::ui::UiCanvasData data){
    const bool world=data.render_mode==UiCanvasRenderMode::WorldSpace;
    Fields<10> f{target};f.boolean("Enabled",ComponentPropertyId::UICanvasEnabled,data.enabled);
    // Keep the existing field order/IDs and immediately captured item events.
    // Inactive mode values are retained for a later switch, not rewritten.
    ImGui::BeginDisabled(world);
    f.vector("Reference Resolution",ComponentPropertyId::UICanvasReferenceResolution,data.reference_resolution,1,1,16384);
    f.enumeration("Scale Mode",ComponentPropertyId::UICanvasScaleMode,ComponentPropertyEnumType::UICanvasScaleMode,static_cast<int>(data.scale_mode),"Constant Pixel Size\0Scale With Screen Size\0");
    const bool match=ImGui::SliderFloat("Match Width Or Height",&data.match_width_or_height,0,1);f.put(ComponentPropertyId::UICanvasMatchWidthOrHeight,data.match_width_or_height,match);
    ImGui::EndDisabled();
    int order=data.sort_order;const bool sort=ImGui::DragInt("Sort Order",&order,1);f.put(ComponentPropertyId::UICanvasSortOrder,int32_t(order),sort);
    f.enumeration("Render Mode",ComponentPropertyId::UICanvasRenderMode,ComponentPropertyEnumType::UICanvasRenderMode,
        static_cast<int>(data.render_mode),"Screen Space Overlay\0World Space\0");
    ImGui::BeginDisabled(!world);
    f.vector("World Size (UI Units)",ComponentPropertyId::UICanvasWorldSize,data.world_size,1,1,16384);
    f.vector("World Pivot",ComponentPropertyId::UICanvasWorldPivot,data.world_pivot,.005f,0,1);
    const bool units_changed=ImGui::DragFloat("World Units Per UI Unit",&data.world_units_per_ui_unit,.001f,1e-6f,1000,"%.6g");
    f.put(ComponentPropertyId::UICanvasWorldUnitsPerUiUnit,data.world_units_per_ui_unit,units_changed);
    f.enumeration("World Pointer",ComponentPropertyId::UICanvasWorldPointerMode,ComponentPropertyEnumType::UICanvasWorldPointerMode,
        static_cast<int>(data.world_pointer_mode),"Disabled\0Collider Blocking (MVP)\0");
    ImGui::EndDisabled();
    ImGui::TextWrapped("%s",i18n::text(world
        ? "World Size is the local UI layout size; World Units Per UI Unit sets its world scale. Screen scaling is inactive."
        : "Overlay uses Reference Resolution and screen scaling. World settings are retained but inactive."));
    if(world) {
        ImGui::TextWrapped("%s",i18n::text("Place the Canvas root with Transform/Gizmo; edit child Rects in UI Editor. Child 3D dragging is not supported."));
        ImGui::TextWrapped("%s",i18n::text("World pointer MVP: blockers require supported Colliders; not visual occlusion."));
    }
    return f.edits;
}
std::array<InspectorPropertyEdit,8> draw_ui_rect_fields(const InspectorPropertyTarget& target,sentwin::runtime::ui::UiRectData data){
    Fields<8> f{target};f.boolean("Enabled",ComponentPropertyId::UIRectEnabled,data.enabled);
    f.vector("Anchor Min",ComponentPropertyId::UIRectAnchorMin,data.anchor_min,.005f,0,1);
    f.vector("Anchor Max",ComponentPropertyId::UIRectAnchorMax,data.anchor_max,.005f,0,1);
    f.vector("Pivot",ComponentPropertyId::UIRectPivot,data.pivot,.005f,0,1);
    f.vector("Anchored Position",ComponentPropertyId::UIRectAnchoredPosition,data.anchored_position,1,-100000,100000);
    f.vector("Size Delta",ComponentPropertyId::UIRectSizeDelta,data.size_delta,1,-100000,100000);
    f.vector("Minimum Size",ComponentPropertyId::UIRectMinimumSize,data.minimum_size,1,0,100000);
    f.scalar("Rotation (degrees)",ComponentPropertyId::UIRectRotation,data.rotation_degrees,1,-3600,3600);
    ImGui::TextDisabled("Layout requires an active Canvas; add UI Image for a visible rectangle.");return f.edits;
}
std::array<InspectorPropertyEdit,5> draw_ui_image_fields(const InspectorPropertyTarget& target,sentwin::runtime::ui::UiImageData data){
    Fields<5> f{target};f.boolean("Enabled",ComponentPropertyId::UIImageEnabled,data.enabled);
    f.color("Tint Color",ComponentPropertyId::UIImageColor,data.color);
    const bool changed=ImGui::SliderFloat("Opacity",&data.opacity,0,1);f.put(ComponentPropertyId::UIImageOpacity,data.opacity,changed);
    f.boolean("Maintain Aspect",ComponentPropertyId::UIImageMaintainAspect,data.maintain_aspect);
    f.boolean("Raycast Target",ComponentPropertyId::UIImageRaycastTarget,data.raycast_target);
    ImGui::TextDisabled("Tint multiplies the Texture; Raycast Target is reserved for UI input.");return f.edits;
}
std::array<InspectorPropertyEdit,2> draw_ui_text_content(const InspectorPropertyTarget& target,const sentwin::runtime::ui::UiTextData& data){
    Fields<2> f{target};f.boolean("Enabled",ComponentPropertyId::UITextEnabled,data.enabled);
    // Same call-local 64 KiB buffer as before; live edit/Before belong to ImGui
    // and the unique EditSession, never a second persistent Text snapshot.
    std::array<char,65537> buffer{};std::memcpy(buffer.data(),data.utf8_text.data(),std::min(data.utf8_text.size(),buffer.size()-1));
    const bool changed=ImGui::InputTextMultiline("Text",buffer.data(),buffer.size(),ImVec2(-1,ImGui::GetTextLineHeight()*4));
    f.put(ComponentPropertyId::UITextContent,std::string(buffer.data()),changed);return f.edits;
}
std::array<InspectorPropertyEdit,6> draw_ui_text_style(const InspectorPropertyTarget& target,sentwin::runtime::ui::UiTextData data){
    Fields<6> f{target};f.scalar("Font Size",ComponentPropertyId::UITextFontSize,data.font_size,.25f,1,256);
    f.color("Color",ComponentPropertyId::UITextColor,data.color);
    f.enumeration("Horizontal",ComponentPropertyId::UITextHorizontalAlign,ComponentPropertyEnumType::UITextHorizontalAlign,static_cast<int>(data.horizontal_align),"Left\0Center\0Right\0");
    f.enumeration("Vertical",ComponentPropertyId::UITextVerticalAlign,ComponentPropertyEnumType::UITextVerticalAlign,static_cast<int>(data.vertical_align),"Top\0Middle\0Bottom\0");
    f.boolean("Wrap",ComponentPropertyId::UITextWrap,data.wrap);f.boolean("Clip",ComponentPropertyId::UITextClip,data.clip);
    ImGui::TextDisabled("UTF-8 text; rich text and input editing are not supported.");return f.edits;
}
std::array<InspectorPropertyEdit,6> draw_ui_button_fields(const InspectorPropertyTarget& target,sentwin::runtime::ui::UiButtonData data,std::optional<uint64_t> clicks){
    Fields<6> f{target};f.boolean("Enabled",ComponentPropertyId::UIButtonEnabled,data.enabled);f.boolean("Interactable",ComponentPropertyId::UIButtonInteractable,data.interactable);
    constexpr ComponentPropertyId ids[]{ComponentPropertyId::UIButtonNormalColor,ComponentPropertyId::UIButtonHoveredColor,ComponentPropertyId::UIButtonPressedColor,ComponentPropertyId::UIButtonDisabledColor};
    constexpr const char* labels[]{"Normal Color","Hovered Color","Pressed Color","Disabled Color"};
    for(size_t i=0;i<4;++i)f.color(labels[i],ids[i],data.state_colors[i]);
    if(clicks)ImGui::Text("Runtime Clicks: %llu",static_cast<unsigned long long>(*clicks));
    else ImGui::TextDisabled("Click count is available during Play; C# callback is not connected.");return f.edits;
}
std::array<InspectorPropertyEdit,12> draw_ui_input_field_fields(
    const InspectorPropertyTarget& target, sentwin::runtime::ui::UiInputFieldData data) {
    Fields<12> f{target};
    f.boolean("Enabled", ComponentPropertyId::UIInputFieldEnabled, data.enabled);
    f.boolean("Interactable", ComponentPropertyId::UIInputFieldInteractable, data.interactable);
    f.boolean("Read Only", ComponentPropertyId::UIInputFieldReadOnly, data.read_only);
    f.boolean("Password", ComponentPropertyId::UIInputFieldPassword, data.password);
    f.boolean("Allow Password Paste",ComponentPropertyId::UIInputFieldAllowPasswordPaste,data.allow_password_paste);
    if (!data.initial_text.empty()) ImGui::TextDisabled("Clear Initial Text before enabling Password.");
    std::array<char,65537> initial{}, placeholder{};
    std::memcpy(initial.data(), data.initial_text.data(), data.initial_text.size());
    std::memcpy(placeholder.data(), data.placeholder.data(), data.placeholder.size());
    ImGui::BeginDisabled(data.password);
    const bool initial_changed = ImGui::InputText("Initial Text", initial.data(), initial.size());
    f.put(ComponentPropertyId::UIInputFieldInitialText, std::string(initial.data()), initial_changed);
    ImGui::EndDisabled();
    const bool placeholder_changed = ImGui::InputText("Placeholder", placeholder.data(), placeholder.size());
    f.put(ComponentPropertyId::UIInputFieldPlaceholder, std::string(placeholder.data()), placeholder_changed);
    int limit = static_cast<int>(data.max_graphemes);
    const bool limit_changed = ImGui::DragInt("Maximum Graphemes", &limit, 1, 0, 65536);
    f.put(ComponentPropertyId::UIInputFieldMaxGraphemes, static_cast<std::uint32_t>(std::clamp(limit,0,65536)), limit_changed);
    f.scalar("Font Size",ComponentPropertyId::UIInputFieldFontSize,data.font_size,.25f,1,256);
    f.scalar("Padding",ComponentPropertyId::UIInputFieldPadding,data.padding,.25f,0,256);
    f.color("Text Color",ComponentPropertyId::UIInputFieldTextColor,data.text_color);
    f.color("Background Color",ComponentPropertyId::UIInputFieldBackgroundColor,data.background_color);
    ImGui::TextDisabled("Runtime: click/drag, Shift arrows, primary+A/C/X/V, Tab. Enter submits; Escape cancels.");
    ImGui::TextDisabled("Password Show/Hide is runtime-only. Runtime text Undo/Redo is not supported.");
    return f.edits;
}
InspectorResourceAction draw_ui_image_reference(const InspectorUIResourceDisplay& data){
    const char* state = data.uuid.empty() ? "Unbound" :
        data.wrong_type ? "Load Failed" : data.missing ? "Texture Missing" : "Bound";
    const auto tone = data.wrong_type ? InspectorSlotTone::Failed :
        data.missing ? InspectorSlotTone::Missing : InspectorSlotTone::Neutral;
    inspector_slot_summary("Texture", !data.uuid.empty() && data.known ? std::string_view(data.label) : std::string_view{},
        state, tone, data.missing && !data.wrong_type);
    auto result = inspector_slot_drop(project_drag_payload::asset);
    const auto select = std::string(i18n::text("Select Texture...")) + "###Select Texture...";
    const auto clear = std::string(i18n::text("Clear Texture")) + "###Clear Texture";
    const auto action = inspector_slot_actions(select.c_str(), clear.c_str(), true, !data.uuid.empty());
    if (action != InspectorResourceAction::Kind::None) result.kind = action;
    if (!data.uuid.empty() && inspector_slot_details("InspectorUIImageTextureDetails")) {
        inspector_slot_detail("UUID", data.uuid);
        inspector_slot_detail("Path", data.path);
        if (data.missing) {
            inspector_slot_detail("Reason", i18n::text(data.wrong_type ? "Texture type is invalid" : "Texture UUID is unavailable; reference retained."));
            inspector_slot_detail("Fallback", i18n::text("UI missing-texture placeholder"));
        }
    }
    return result;
}
InspectorResourceAction draw_ui_font_reference(const InspectorUIResourceDisplay& data){
    InspectorResourceAction result;if(ImGui::Button(("Font: "+data.label+"###SelectUITextFont").c_str(),ImVec2(-1,0)))result.kind=InspectorResourceAction::Kind::Select;
    accept_ui_resource_drop(result);return result;
}
void draw_ui_font_warning(const InspectorUIResourceDisplay& data){
    if(!data.uuid.empty()&&!data.known)ImGui::TextDisabled("Font UUID: %s",data.uuid.c_str());
}
}
