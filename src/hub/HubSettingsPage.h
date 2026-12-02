#pragma once
#include "HubPlatform.h"
namespace sentwin::hub {
struct HubSettingsPageGeometry { ImVec2 theme_min{}, theme_max{}; };
// Presentation of immutable cached settings; caller applies/persists returned intents.
HubSettingsPageGeometry draw_settings_content(const HubUiFrame& frame, HubUiActions& actions, HubLanguage language);
} // namespace sentwin::hub
