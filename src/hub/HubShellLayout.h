#pragma once
#include "HubTheme.h"
#include "HubLocalization.h"
#include <array>
#include <algorithm>
#include <cmath>

namespace nexus::hub {
enum class HubPage : unsigned char { Projects, Installs, Settings };
struct HubNavigationItem { HubPage page; HubTextId text; };
inline constexpr std::array<HubNavigationItem, 3> hub_navigation{{
    {HubPage::Projects, HubTextId::Projects}, {HubPage::Installs, HubTextId::Installs2},
    {HubPage::Settings, HubTextId::Settings2}}};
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
} // namespace nexus::hub
