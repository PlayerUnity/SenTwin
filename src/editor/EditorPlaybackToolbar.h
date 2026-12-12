#pragma once

#include "EditorPlayModeController.h"

namespace sentwin::editor {
enum class PlaybackToolbarAction { None, TogglePlay, TogglePause, Step };

PlaybackToolbarAction draw_playback_toolbar(EditorPlayState state, bool has_scene,
    const char* scene_label, const char* scene_path);
float playback_menu_controls_width();
PlaybackToolbarAction draw_menu_bar_playback(EditorPlayState state, bool has_scene);
} // namespace sentwin::editor
