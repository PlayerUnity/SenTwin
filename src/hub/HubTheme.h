#pragma once
#include <imgui.h>

namespace sentwin::hub {
// Immutable logical-pixel specification. Scale once when drawing; timings do not scale.
struct HubThemeMetrics {
    float startup_dialog_width = 520;
    float startup_spinner_diameter = 28, startup_spinner_thickness = 3;
    float startup_spinner_period = 1.35f;
    float sidebar_width = 260, navigation_height = 44;
    ImVec2 content_padding{30, 100}, settings_padding{30, 100};
    ImVec2 sidebar_header_padding{22, 36};
    float brand_icon_size = 48, brand_text_gap = 20;
    float brand_title_size = 24, brand_subtitle_size = 15, brand_line_gap = 4;
    float interface_base_font_size = 15.5f, interface_latin_size_increase = 2;
    float navigation_margin = 16, navigation_padding = 20, navigation_gap = 1;
    float brand_gap = 1, brand_bottom_gap = 19.2f;
    float section_gap = 16, settings_gap = 12;
    float projects_action_gap = 12, projects_title_gap = 2;
    float projects_title_min_width = 240, projects_search_list_gap = 10;
    float project_card_height = 56, project_card_gap = 1, install_card_height = 56;
    ImVec2 project_card_padding{40, 8};
    float project_card_right_padding = 10, project_card_column_gap = 12;
    float project_card_text_gap = 2, project_card_metadata_width = 150;
    float project_list_right_padding = 17;
    ImVec2 button_size{88, 48}, dialog_button_size{88, 36}, icon_button_size{38, 32};
    float input_height = 38;
    ImVec2 search_size{316, 48}, frame_padding{13, 9};
    ImVec2 item_spacing{10, 8}, inner_spacing{6, 4};
    float border_width = 1, selection_border_width = 1.5f;
    float surface_rounding = 5, button_rounding = 5, input_rounding = 2;
    float scrollbar_width = 8, scrollbar_rounding = 2, scrollbar_min_grab = 30;
    float hover_seconds = 0.17f, selection_seconds = 0.21f, page_fade_seconds = 0.18f;
    // Minimum, never fixed height: SenTwin has additional creation fields.
    ImVec2 create_dialog_min{620, 460}, install_dialog_min{520, 420}, error_dialog_min{420, 180};
    ImVec2 dialog_padding{28, 26}, window_min{960, 640};
    float dialog_footer_gap = 20;
    ImVec2 create_form_padding{12, 0};
    float create_form_gap = 16, create_field_gap = 7, create_header_gap = 4;
    float create_browse_width = 92, create_chooser_gap = 8, create_default_height = 660;
    float empty_state_height = 300;
    ImVec2 badge_padding{9, 4};
    float badge_rounding = 2;
    // Existing grids retain their topology; only surfaces/controls are migrated.
    float project_grid_gap = 14, project_grid_min_width = 300, project_grid_height = 236;
    float install_detail_height = 256, install_detail_gap = 16;
    ImVec2 install_row_padding{16, 10}, install_environment_padding{16, 12};
    float install_row_gap = 0, install_column_gap = 14, install_header_bottom_gap = 12;
    float install_version_width = 64, install_state_width = 62, install_environment_height = 130;
    float install_locate_width = 90, install_package_width = 130, install_header_left = 4;
    float install_task_height = 50, install_progress_height = 6;
    float settings_row_height = 84, settings_control_width = 260;
    ImVec2 settings_card_padding{28, 18};
    float settings_card_spacing = 12, settings_label_gap = 6;
    float settings_language_width = 172, settings_theme_width = 172;
    float notice_height = 72, error_height = 132;
    ImVec2 discussion_hero_padding{30, 30};
    float discussion_copy_gap = 8, discussion_brand_gap = 26;
    float discussion_brand_width = 100, discussion_copy_min_width = 280;
};
struct HubThemePalette {
    ImVec4 background, surface, surface_hover, surface_selected, input;
    ImVec4 sidebar, sidebar_border, navigation_hover, navigation_selected;
    ImVec4 text, text_secondary, text_muted, border, border_hover;
    ImVec4 accent, accent_hover, accent_pressed, accent_text;
    ImVec4 button, button_hover, button_pressed, disabled, disabled_text;
    ImVec4 danger, warning, success;
};
enum class HubTextRole { Body, PageTitle, Subtitle, Brand, Navigation, CardName,
    CardPath, Caption, DialogTitle, FieldLabel, SectionTitle };
struct HubTextStyle { float size; int weight; ImVec4 color; };
enum class HubControlState { Normal, Hovered, Pressed, Selected, Disabled };
enum class HubButtonKind { Secondary, Primary, Danger };
struct HubControlStyle { ImVec4 background, text, border; };
class HubTheme {
public:
    static const HubThemeMetrics& metrics();
    static const HubThemePalette& palette(bool dark);
    static const HubThemePalette& palette() { return palette(dark_); }
    static float sanitize_scale(float scale);
    static HubTextStyle text_style(HubTextRole role, bool dark);
    static HubControlStyle button_style(HubButtonKind kind, HubControlState state, bool dark);
    static HubControlStyle card_style(HubControlState state, bool dark);
    static HubControlStyle navigation_style(HubControlState state, bool dark);
    static HubControlStyle input_style(HubControlState state, bool dark);
    static ImGuiStyle make_style(float dpi_scale, bool dark);
    static void apply(float dpi_scale, bool dark = true);
    static bool button(const char* label, HubButtonKind kind = HubButtonKind::Secondary,
                       bool enabled = true, ImVec2 logical_size = {0, 0});
    static bool dark() { return dark_; }
    static float scale() { return dpi_scale_; }
    static float px(float value) { return value * dpi_scale_; }
    static ImVec2 px(ImVec2 value) { return {px(value.x), px(value.y)}; }
    // Legacy page adapters; remove as pages adopt metrics(). Do not rearrange this step.
    static float sidebar_width() { return px(196); }
    static float toolbar_height() { return px(38); }
    static float status_bar_height() { return px(28); }
    static ImVec2 primary_button_size() { return px(ImVec2{118, 34}); }
private:
    static float dpi_scale_;
    static bool dark_;
};
} // namespace sentwin::hub
