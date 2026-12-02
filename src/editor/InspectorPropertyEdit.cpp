#include "InspectorPropertyEdit.h"
#include <imgui.h>

namespace sentwin::editor {
InspectorPropertyEdit capture_inspector_property_item(const InspectorPropertyTarget& target,
    sentwin::scene::ComponentPropertyId property, sentwin::scene::ComponentPropertyValue candidate,
    bool changed, bool discrete) {
    const bool active = ImGui::IsItemActive();
    return {target, property, std::move(candidate), {ImGui::IsItemActivated(), ImGui::IsItemDeactivated(),
        active && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)),
        active && ImGui::IsKeyPressed(ImGuiKey_Escape), changed, discrete}};
}
} // namespace sentwin::editor
