#include "DirectionalLightComponentDrawer.h"
#include "EditorI18n.h"
#include "LinearColorEdit.h"
#include <imgui.h>

namespace sentwin::editor {
std::array<InspectorPropertyEdit, 8> draw_directional_light_component_fields(
    const InspectorPropertyTarget& target, DirectionalLightDrawerData data) {
    using sentwin::scene::ComponentPropertyId;
    std::array<InspectorPropertyEdit, 8> edits;
    float color[3]{data.color.r, data.color.g, data.color.b};
    const bool color_edited = linear_color_edit3(i18n::text("Color"), color);
    edits[0] = capture_inspector_property_item(target, ComponentPropertyId::DirectionalLightColor,
        glm::vec3(color[0], color[1], color[2]), color_edited);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", i18n::text("RGB values are linear; color textures decode sRGB once. Intensity uses relative units."));
    const bool intensity = ImGui::DragFloat(i18n::text("Intensity"), &data.intensity, 0.05f, 0.0f, 100.0f);
    edits[1] = capture_inspector_property_item(target, ComponentPropertyId::DirectionalLightIntensity, data.intensity, intensity);
    ImGui::SeparatorText(i18n::text("Shadows"));
    const bool cast = ImGui::Checkbox(i18n::text("Cast Shadows"), &data.cast_shadows);
    edits[2] = capture_inspector_property_item(target, ComponentPropertyId::DirectionalLightCastShadows, data.cast_shadows, cast);
    const auto shadow = [&](size_t index, const char* label, ComponentPropertyId property,
        float& value, float speed, float minimum, float maximum) {
        const bool edited = ImGui::DragFloat(i18n::text(label), &value, speed, minimum, maximum);
        edits[index] = capture_inspector_property_item(target, property, value, edited);
    };
    shadow(3, "Shadow Strength", ComponentPropertyId::DirectionalLightShadowStrength, data.shadow_strength, 0.01f, 0.0f, 1.0f);
    shadow(4, "Shadow Bias", ComponentPropertyId::DirectionalLightShadowBias, data.shadow_bias, 0.0001f, 0.0f, 0.1f);
    shadow(5, "Shadow Normal Bias", ComponentPropertyId::DirectionalLightShadowNormalBias, data.shadow_normal_bias, 0.001f, 0.0f, 1.0f);
    shadow(6, "Shadow Distance", ComponentPropertyId::DirectionalLightShadowDistance, data.shadow_distance, 1.0f, 0.1f, 100000.0f);
    constexpr std::array<std::uint32_t, 3> resolutions{1024, 2048, 4096};
    int index = data.shadow_resolution == 1024 ? 0 : data.shadow_resolution == 4096 ? 2 : 1;
    const bool resolution = ImGui::Combo(i18n::text("Shadow Resolution"), &index, "1024\0" "2048\0" "4096\0");
    if (resolution) data.shadow_resolution = resolutions[index];
    edits[7] = capture_inspector_property_item(target, ComponentPropertyId::DirectionalLightShadowResolution, data.shadow_resolution, resolution, true);
    return edits;
}
}
