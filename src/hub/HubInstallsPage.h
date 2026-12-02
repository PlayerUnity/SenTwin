#pragma once
#include "HubPlatform.h"

namespace sentwin::hub {
enum class HubInstallationDisplayState { Pending, Available, Missing, Damaged };
inline HubInstallationDisplayState installation_display_state(EditorInstallationValidationState state) {
    using S = EditorInstallationValidationState;
    switch (state) {
    case S::Unchecked: return HubInstallationDisplayState::Pending;
    case S::Valid: return HubInstallationDisplayState::Available;
    case S::InvalidPath: case S::ExecutableMissing: return HubInstallationDisplayState::Missing;
    default: return HubInstallationDisplayState::Damaged;
    }
}
struct HubInstallsPageStats {
    int drawn_rows = 0, active_install_tasks = 0;
    ImVec2 locate_min{}, locate_max{}, install_min{}, install_max{};
};
// Draw registry/task snapshots only. No filesystem validation or service invocation.
HubInstallsPageStats draw_installs_content(const HubUiFrame& frame, HubUiActions& actions, HubLanguage language);
} // namespace sentwin::hub
