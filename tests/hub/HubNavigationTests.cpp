#include "../../src/hub/HubShellLayout.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <limits>
using namespace sentwin::hub;
static void check(bool value) { if (!value) { std::fputs("Hub navigation/layout contract failed\n", stderr); std::exit(1); } }
int main() {
    HubNavigationState state;
    check(state.page() == HubPage::Projects);
    check(hub_navigation.size() == 3);
    for (const auto& item : hub_navigation) {
        state.select(item.page); check(state.page() == item.page);
        check(!state.select(item.page));
        for (auto language : {HubLanguage::ZhCN, HubLanguage::EnUS}) {
            check(!HubLocalizationCatalog::text(language, item.text).empty());
            check(state.page() == item.page); // translation never changes identity
        }
    }
    check(!state.select(static_cast<HubPage>(255)));
    check(!state.select(static_cast<HubPage>(3))); // Removed Discussion identity must not be reachable.
    check(state.page() == HubPage::Installs);
    for (float dpi : {1.0f, 1.25f, 1.5f, 2.0f}) {
        const auto minimum = HubShellLayout::calculate(0, 0, dpi).minimum_window;
        const auto shell = HubShellLayout::calculate(minimum.x, minimum.y, dpi);
        check(shell.sidebar_width == HubTheme::metrics().sidebar_width * dpi && shell.content_width > 0);
        const auto& brand = HubTheme::metrics();
        // Text must remain inside the sidebar; its right inset need not equal the logo's left inset.
        check((brand.sidebar_header_padding.x + brand.brand_icon_size +
               brand.brand_text_gap + 10 * brand.brand_subtitle_size) * dpi <= shell.sidebar_width);
        check(shell.sidebar_width + shell.content_width == minimum.x);
        check(shell.height == minimum.y);
        // Both supported languages fit at minimum width using current body font metrics.
        for (auto lang : {HubLanguage::ZhCN, HubLanguage::EnUS}) {
            ImGui::CreateContext();
            auto& io = ImGui::GetIO();
            io.Fonts->AddFontDefault();
            unsigned char* pixels; int width, height;
            io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
            io.DisplaySize = {minimum.x, minimum.y}; io.DeltaTime = 1.0f / 60;
            ImGui::NewFrame();
            const float open = std::max(118.0f, ImGui::CalcTextSize(HubLocalizationCatalog::text(lang, HubTextId::OpenProject).data()).x + 20) * dpi;
            const float create = std::max(118.0f, ImGui::CalcTextSize(HubLocalizationCatalog::text(lang, HubTextId::NewProject).data()).x + 20) * dpi;
            const float available = shell.content_width - 56 * dpi;
            const auto toolbar = HubProjectToolbarLayout::calculate(available, 177 * dpi, open, create, 10 * dpi, 48 * dpi);
            check(!toolbar.wrap_buttons && toolbar.height <= 106 * dpi);
            check(open + create + 10 * dpi <= available);
            ImGui::EndFrame(); ImGui::DestroyContext();
        }
    }
    const auto narrow = HubProjectToolbarLayout::calculate(300, 177, 118, 118, 10, 38);
    check(narrow.wrap_search && !narrow.wrap_buttons && narrow.height == 86);
    check(HubProjectToolbarLayout::calculate(200, 177, 118, 118, 10, 38).wrap_buttons);
    const auto empty = HubShellLayout::calculate(-1, std::numeric_limits<float>::quiet_NaN(), 1);
    check(empty.height == 0 && empty.content_width == 0 && empty.sidebar_width == 0);
    for (bool dark : {false, true}) {
        const auto normal = HubTheme::navigation_style(HubControlState::Normal, dark);
        const auto hover = HubTheme::navigation_style(HubControlState::Hovered, dark);
        const auto selected = HubTheme::navigation_style(HubControlState::Selected, dark);
        check(normal.background.x != hover.background.x && hover.background.x != selected.background.x);
        for (const auto& item : hub_navigation) {
            state.select(item.page);
            const auto current = HubTheme::navigation_style(HubControlState::Selected, dark);
            check(current.background.x == selected.background.x && current.background.y == selected.background.y && current.background.z == selected.background.z);
            check(current.background.z == HubTheme::palette(dark).navigation_selected.z);
        }
    }
    std::puts("Hub default page, navigation, localisation, resize and DPI passed");
}
