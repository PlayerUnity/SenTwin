#pragma once

#include <imgui.h>

namespace nexus::hub {

class HubTheme {
public:
    static void apply(float dpi_scale, bool dark = true);
    static bool dark() { return dark_; }
    static float scale() { return dpi_scale_; }
    static float px(float value) { return value * dpi_scale_; }
    static float sidebar_width() { return px(196.0f); }
    static float toolbar_height() { return px(38.0f); }
    static float status_bar_height() { return px(28.0f); }
    static ImVec2 primary_button_size() {
        return {px(118.0f), px(34.0f)};
    }

private:
    static float dpi_scale_;
    static bool dark_;
};

} // namespace nexus::hub
