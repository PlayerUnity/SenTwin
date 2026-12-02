#include "../../src/hub/HubTheme.h"
#include <cmath>
#include <cstdio>
#include <limits>
#include <cstdlib>
#include <initializer_list>

using namespace sentwin::hub;
static void check(bool ok) { if (!ok) { std::fputs("Hub theme contract failed\n", stderr); std::exit(1); } }
static bool near(float a, float b) { return std::abs(a - b) < 0.02f; }
int main() {
    check(HubTheme::metrics().sidebar_width == 260);
    check(HubTheme::metrics().brand_icon_size == 48);
    check(HubTheme::metrics().brand_text_gap == 20);
    check(HubTheme::metrics().brand_title_size == 24);
    check(HubTheme::metrics().interface_latin_size_increase == 2);
    check(HubTheme::metrics().brand_subtitle_size == 15);
    check(HubTheme::metrics().brand_title_size + HubTheme::metrics().brand_subtitle_size <
          HubTheme::metrics().brand_icon_size);
    check(near(HubTheme::metrics().brand_bottom_gap, 19.2f));
    check(HubTheme::metrics().project_card_gap == 1);
    check(HubTheme::metrics().sidebar_header_padding.y >= 32);
    check(HubTheme::metrics().project_card_height == 56);
    check(HubTheme::metrics().create_dialog_min.y > 390);
    for (float bad : {0.0f, -1.0f, std::numeric_limits<float>::infinity(),
                      std::numeric_limits<float>::quiet_NaN()})
        check(HubTheme::sanitize_scale(bad) == 1);
    check(HubTheme::sanitize_scale(10) == 2.5f);
    for (bool dark : {false, true}) {
        const auto& p = HubTheme::palette(dark);
        check(p.accent.z > p.accent.x && p.accent.z > p.accent.y);
        check(p.danger.x > p.danger.z && p.accent.z != p.danger.z);
        check(p.background.x != p.sidebar.x && p.surface.x != p.background.x);
        check(dark ? p.text.x > p.background.x : p.text.x < p.background.x);
        for (auto kind : {HubButtonKind::Secondary, HubButtonKind::Primary, HubButtonKind::Danger}) {
            auto disabled = HubTheme::button_style(kind, HubControlState::Disabled, dark);
            check(near(disabled.text.x, p.disabled_text.x));
            check(near(disabled.background.x, p.disabled.x));
        }
        check(near(HubTheme::card_style(HubControlState::Selected, dark).border.x, p.accent.x));
        check(HubTheme::text_style(HubTextRole::PageTitle, dark).size == 23);
        for (float dpi : {1.0f, 1.25f, 1.5f, 2.0f, 2.5f}) {
            const auto s = HubTheme::make_style(dpi, dark);
            check(near(s.ScrollbarSize, 8 * dpi));
            check(near(s.WindowPadding.x, std::floor(16 * dpi)));
            for (const auto& c : s.Colors)
                for (float value : {c.x, c.y, c.z, c.w}) check(std::isfinite(value) && value >= 0 && value <= 1);
        }
    }
    ImGui::CreateContext();
    HubTheme::apply(1.25f, true);
    const float width = ImGui::GetStyle().ScrollbarSize;
    HubTheme::apply(1.25f, true);
    check(ImGui::GetStyle().ScrollbarSize == width);
    check(near(HubTheme::px(HubTheme::metrics().sidebar_width), 325));
    HubTheme::apply(1, false);
    check(!HubTheme::dark() && HubTheme::scale() == 1);
    check(ImGui::GetStyle().ScrollbarSize == 8);
    ImGui::DestroyContext();
    std::puts("HubTheme: palette/state/metrics/DPI/idempotence passed");
}
