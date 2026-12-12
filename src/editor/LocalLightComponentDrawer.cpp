#include "LocalLightComponentDrawer.h"
#include "EditorI18n.h"
#include "EditorTheme.h"
#include "LinearColorEdit.h"
#include <imgui.h>
#include <algorithm>

namespace sentwin::editor {
namespace {
using EditorTheme::InspectorRows;

template<class Data>
std::vector<InspectorPropertyEdit> common(const InspectorPropertyTarget& target, Data data,
    sentwin::scene::ComponentPropertyId color, sentwin::scene::ComponentPropertyId intensity,
    sentwin::scene::ComponentPropertyId range) {
    std::vector<InspectorPropertyEdit> edits;
    edits.reserve(10);
    bool changed = linear_color_edit3(InspectorRows::field(i18n::text("Linear RGB")).c_str(), &data.color.x);
    edits.push_back(capture_inspector_property_item(target, color, data.color, changed));
    changed = ImGui::DragFloat(InspectorRows::field(i18n::text("Intensity")).c_str(), &data.intensity, .05f, 0.f, 10000.f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
    edits.push_back(capture_inspector_property_item(target, intensity, data.intensity, changed));
    ImGui::SetItemTooltip("%s", i18n::text("Linear RGB; relative intensity [0, 10000], not lumens."));
    changed = ImGui::DragFloat(InspectorRows::field(i18n::text("Range")).c_str(), &data.range, .05f, .001f, 100000.f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
    edits.push_back(capture_inspector_property_item(target, range, data.range, changed));
    ImGui::SetItemTooltip("%s", i18n::text("Range: [0.001, 100000] world units; independent of Transform scale."));
    return edits;
}
void shadow_fields(std::vector<InspectorPropertyEdit>& edits,const InspectorPropertyTarget& target,
    sentwin::scene::LocalShadowSettings s,bool spot) {
    using I=sentwin::scene::ComponentPropertyId;
    ImGui::SeparatorText(i18n::text("Shadows"));
    bool changed=ImGui::Checkbox(InspectorRows::field(i18n::text("Cast Shadows")).c_str(), &s.cast_shadows);
    edits.push_back(capture_inspector_property_item(target,spot?I::SpotLightCastShadows:I::PointLightCastShadows,s.cast_shadows,changed));
    const auto scalar=[&](const char* label,float& v,float step,float maximum,I point,I cone) {
        bool c=ImGui::DragFloat(InspectorRows::field(i18n::text(label)).c_str(), &v, step, 0, maximum, "%.4f", ImGuiSliderFlags_AlwaysClamp);
        edits.push_back(capture_inspector_property_item(target,spot?cone:point,v,c));
    };
    scalar("Shadow Strength",s.strength,.01f,1,I::PointLightShadowStrength,I::SpotLightShadowStrength);
    const auto advanced = std::string(i18n::text("Advanced")) + "###InspectorAdvancedShadows";
    if (!InspectorRows::section(advanced.c_str())) return;

    scalar("Shadow Bias",s.depth_bias,.0001f,.05f,I::PointLightShadowBias,I::SpotLightShadowBias);
    if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",i18n::text("Local shadow depth bias: projected depth [0, 0.05]."));
    scalar("Shadow Normal Bias",s.normal_bias,.001f,1,I::PointLightShadowNormalBias,I::SpotLightShadowNormalBias);
    if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",i18n::text("Local shadow normal bias: world units [0, 1]."));
    constexpr std::uint32_t values[]{256,512,1024};int index=s.resolution==256?0:s.resolution==1024?2:1;
    changed=ImGui::Combo(InspectorRows::field(i18n::text("Shadow Resolution")).c_str(), &index, "256\0" "512\0" "1024\0");
    edits.push_back(capture_inspector_property_item(target,spot?I::SpotLightShadowResolution:I::PointLightShadowResolution,changed?values[index]:s.resolution,changed,true));
    ImGui::TextWrapped("%s",i18n::text(spot?"Spot shadows: fixed 3x3 PCF; current resident geometry only. Blend does not cast.":"Point shadows: 9 direction taps, resolution-dependent angular footprint; not physical soft shadows."));
}
}
std::vector<InspectorPropertyEdit> draw_point_light_component_fields(
    const InspectorPropertyTarget& target, sentwin::scene::PointLightData data) {
    using Id = sentwin::scene::ComponentPropertyId;
    const InspectorRows rows;
    ImGui::PushID("PointLightFields");
    auto edits = common(target, data, Id::PointLightColor, Id::PointLightIntensity, Id::PointLightRange);
    shadow_fields(edits,target,data.shadow,false);
    ImGui::PopID();
    return edits;
}
std::vector<InspectorPropertyEdit> draw_spot_light_component_fields(
    const InspectorPropertyTarget& target, sentwin::scene::SpotLightData data) {
    using Id = sentwin::scene::ComponentPropertyId;
    const InspectorRows rows;
    ImGui::PushID("SpotLightFields");
    auto edits = common(target, data, Id::SpotLightColor, Id::SpotLightIntensity, Id::SpotLightRange);
    glm::vec2 angles(data.inner_spot_angle, data.outer_spot_angle);
    bool changed = ImGui::DragFloat(rows.field(i18n::text("Inner Spot Angle")).c_str(), &angles.x, .1f, 0.f, angles.y, "%.1f", ImGuiSliderFlags_AlwaysClamp);
    edits.push_back(capture_inspector_property_item(target, Id::SpotLightAngles, angles, changed));
    ImGui::SetItemTooltip("%s", i18n::text("Equal spot angles define a hard cone edge."));
    changed = ImGui::DragFloat(rows.field(i18n::text("Outer Spot Angle")).c_str(), &angles.y, .1f, (std::max)(.1f,angles.x), 175.f, "%.1f", ImGuiSliderFlags_AlwaysClamp);
    edits.push_back(capture_inspector_property_item(target, Id::SpotLightAngles, angles, changed));
    ImGui::SetItemTooltip("%s\n%s", i18n::text("Full cone angles in degrees: 0 <= Inner <= Outer; 0.1 <= Outer <= 175."),
        i18n::text("Spot emits along its transformed local -Z; the arrow shows its direction."));
    shadow_fields(edits,target,data.shadow,true);
    ImGui::PopID();
    return edits;
}
} // namespace sentwin::editor
