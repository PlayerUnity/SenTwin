#pragma once

#include <imgui.h>

namespace sentwin::editor {

// Stored material/light RGB is already linear. Keep editing that value without
// a save-time conversion. The sRGB swapchain encodes the linear preview swatch.
// Disable ImGui's ambiguous integer/Hex options (they would encode linear RGB
// as if it were sRGB bytes). A future sRGB/Hex input mode needs an explicit
// conversion boundary; it must not change the persisted meaning of this control.
inline constexpr ImGuiColorEditFlags linear_color_edit_flags =
    ImGuiColorEditFlags_Float | ImGuiColorEditFlags_InputRGB |
    ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_NoOptions;

inline bool linear_color_edit3(const char* label, float* linear) {
    return ImGui::ColorEdit3(label, linear, linear_color_edit_flags);
}
inline bool linear_color_edit4(const char* label, float* linear_rgba) {
    return ImGui::ColorEdit4(label, linear_rgba, linear_color_edit_flags);
}

} // namespace sentwin::editor
