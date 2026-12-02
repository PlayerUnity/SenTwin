#pragma once
#include "BuildSettingsWindowModel.h"
#include "BuildSettingsBuildController.h"
#include <array>

namespace sentwin::editor {
enum class BuildSettingsPanelRequest { None, AddOpenScene, Reload, Build, BuildAndRun, CancelBuild };
BuildSettingsPanelRequest draw_build_settings_panel(BuildSettingsWindowModel& model,
    BuildSettingsBuildController& build, std::array<char, 1024>& output_path,
    bool& open, bool edits_allowed);
}
