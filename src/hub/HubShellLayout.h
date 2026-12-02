#pragma once
#include "HubTheme.h"
#include "HubLocalization.h"
#include <array>
#include <algorithm>
#include <cmath>

namespace sentwin::hub {
enum class HubPage : unsigned char { Projects, Installs, Settings };
struct HubNavigationItem { HubPage page; HubTextId text; };
inline constexpr std::array<HubNavigationItem, 3> hub_navigation{{
    {HubPage::Projects, HubTextId::Projects}, {HubPage::Settings, HubTextId::Settings2},
    {HubPage::Installs, HubTextId::Installs2}}};
class HubNavigationState {
public:
    HubPage page() const { return page_; }
    bool select(HubPage value) {
        for (const auto& item : hub_navigation) if (item.page == value) {
            const bool changed = page_ != value; page_ = value; return changed;
        }
        return false;
    }
private:
    HubPage page_ = HubPage::Projects;
};
struct HubShellLayout {
    float sidebar_width = 0, content_width = 0, height = 0;
    ImVec2 minimum_window{};
    static HubShellLayout calculate(float width, float height, float dpi) {
        const float s = HubTheme::sanitize_scale(dpi);
        const auto& m = HubTheme::metrics();
        width = std::isfinite(width) ? std::max(0.0f, width) : 0;
        height = std::isfinite(height) ? std::max(0.0f, height) : 0;
        const float sidebar = std::min(width, m.sidebar_width * s);
        return {sidebar, std::max(0.0f, width - sidebar), height,
                {std::ceil(m.window_min.x * s), std::ceil(m.window_min.y * s)}};
    }
};
// Original 1920x1080 canvas: list surface (298,105,1581,798), empty surface
// (285,100,1581,798). Windowed layouts keep type/control sizes and reduce margins.
struct HubContentLayout {
    ImVec2 origin{}, size{};
    static HubContentLayout calculate(float width, float height, float dpi, bool empty) {
        const float s = HubTheme::sanitize_scale(dpi);
        const bool reference = width >= 1665 * s;
        const float left = (reference ? (empty ? 30 : 43) : 24) * s;
        const float top = (reference ? (empty ? 100 : 105) : 24) * s;
        return {{left, top}, {reference ? 1581 * s : std::max(1.0f, width - 2 * left),
            reference ? std::max(1.0f, std::min(798 * s, height - top - 24 * s)) : std::max(1.0f, height - top - 24 * s)}};
    }
};
// Project-page flow at the Infernux-sized window. Margins stay modest;
// the content surface grows with the window rather than shrinking typography.
struct HubProjectPageLayout {
    static HubContentLayout calculate(float width, float height, float dpi) {
        const float s = HubTheme::sanitize_scale(dpi);
        return {{20 * s, 52 * s}, {std::max(1.0f, width - 40 * s),
            std::max(1.0f, height - 76 * s)}};
    }
};
// Responsive toolbar, independent of language; pass measured localised button widths.
struct HubProjectToolbarLayout {
    float search_width = 0, height = 0;
    bool wrap_search = false, wrap_buttons = false;
    static HubProjectToolbarLayout calculate(float available, float search,
        float open, float create, float gap, float row_height) {
        available = std::max(0.0f, available);
        const bool wrap_search = search + open + create + 2 * gap > available;
        const bool wrap_buttons = open + create + gap > available;
        const int rows = 1 + int(wrap_search) + int(wrap_buttons);
        return {std::min(search, available), rows * row_height + (rows - 1) * gap,
                wrap_search, wrap_buttons};
    }
};
} // namespace sentwin::hub
