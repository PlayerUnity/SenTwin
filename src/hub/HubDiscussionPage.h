#pragma once
#include "HubLocalization.h"
#include <imgui.h>

namespace sentwin::hub {
struct HubDiscussionGeometry {
    ImVec2 hero_min{}, hero_max{};
    bool stacked = false;
};
// Presentation only. No URL, network request or launch intent until a destination is confirmed.
HubDiscussionGeometry draw_discussion_content(HubLanguage language);
}
