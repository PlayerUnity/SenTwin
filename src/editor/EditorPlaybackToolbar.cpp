#include "EditorPlaybackToolbar.h"
#include "EditorI18n.h"
#include "EditorIconAtlas.h"
#include "EditorTheme.h"

namespace sentwin::editor {
namespace {
struct PlaybackLabel {
    const char* text;
    EditorTheme::ColorToken color;
};

PlaybackLabel playback_label(EditorPlayState state) {
    using Color = EditorTheme::ColorToken;
    switch (state) {
    case EditorPlayState::Edit: return {"Editing", Color::TextMuted};
    case EditorPlayState::EnteringPlay: return {"Starting Play", Color::Info};
    case EditorPlayState::Playing: return {"Playing", Color::Info};
    case EditorPlayState::Paused: return {"Paused", Color::Warning};
    case EditorPlayState::Stepping: return {"Stepping", Color::Warning};
    case EditorPlayState::ExitingPlay: return {"Stopping Play", Color::Info};
    case EditorPlayState::RestoreFailed: return {"Scene restore failed", Color::Error};
    }
    return {"Editing", Color::TextMuted};
}
PlaybackToolbarAction draw_playback_buttons(EditorPlayState state, bool has_scene,
    const ImVec2& button_size, float gap) {
    using icons::EditorIcon;
    using Action = PlaybackToolbarAction;
    const bool editing = state == EditorPlayState::Edit;
    const bool playing = state == EditorPlayState::Playing;
    const bool paused = state == EditorPlayState::Paused;
    const bool stepping = state == EditorPlayState::Stepping;
    const bool can_stop = playing || paused || stepping;
    const auto mode = playback_label(state);
    const bool play_clicked = icons::draw_icon_button("##Play", can_stop ? EditorIcon::Stop : EditorIcon::Play,
        playing, i18n::text(can_stop ? "Stop" : editing ? "Play" : mode.text), button_size, editing || can_stop);
    ImGui::SameLine(0.0f, gap);
    const bool pause_clicked = icons::draw_icon_button("##Pause", EditorIcon::Pause, paused || stepping,
        i18n::text(paused ? "Resume" : "Pause"), button_size, has_scene && (playing || paused));
    ImGui::SameLine(0.0f, gap);
    const bool step_clicked = icons::draw_icon_button("##Step", EditorIcon::Step, false,
        i18n::text(paused ? "Step" : "Step is available while paused"), button_size, has_scene && paused);
    if (play_clicked) return Action::TogglePlay;
    if (pause_clicked) return Action::TogglePause;
    return step_clicked ? Action::Step : Action::None;
}

constexpr float menu_button_width = 26.0f;
constexpr float menu_button_gap = 4.0f;
} // namespace

PlaybackToolbarAction draw_playback_toolbar(EditorPlayState state, bool has_scene,
    const char* scene_label, const char* scene_path) {
    const float available = ImGui::GetContentRegionAvail().x;
    if (available < 3.0f) return PlaybackToolbarAction::None;
    const float gap = std::min(EditorTheme::px(5.0f), available / 12.0f);
    const float width = std::min(EditorTheme::px(20.0f), (available - 2.0f * gap) / 3.0f);
    const float side_width = (available - 3.0f * width - 2.0f * gap) * 0.5f;
    const auto start = ImGui::GetCursorScreenPos();
    if (side_width >= EditorTheme::px(56.0f)) {
        EditorTheme::clipped_label(scene_label, side_width - gap);
        if (scene_path && *scene_path) ImGui::SetItemTooltip("%s", scene_path);
        ImGui::SameLine(0.0f, 0.0f);
    }
    ImGui::SetCursorScreenPos({start.x + side_width, start.y});
    const auto action = draw_playback_buttons(state, has_scene, {width, EditorTheme::px(18.0f)}, gap);
    const auto mode = playback_label(state);
    const char* mode_text = i18n::text(mode.text);
    if (ImGui::CalcTextSize(mode_text).x + gap <= side_width) {
        ImGui::SameLine(0.0f, gap);
        ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::color(mode.color));
        EditorTheme::clipped_label(mode_text, side_width - gap);
        ImGui::PopStyleColor();
    }
    return action;
}

float playback_menu_controls_width() {
    return EditorTheme::px(3.0f * menu_button_width + 2.0f * menu_button_gap);
}

PlaybackToolbarAction draw_menu_bar_playback(EditorPlayState state, bool has_scene) {
    using Color = EditorTheme::ColorToken;
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const float left = ImGui::GetWindowPos().x;
    const float window_width = ImGui::GetWindowWidth();
    const float right = left + window_width - EditorTheme::px(8.0f);
    const float available = right - start.x;
    if (available < 3.0f) return PlaybackToolbarAction::None;

    const float gap = std::min(EditorTheme::px(menu_button_gap), available / 12.0f);
    const float button_width = std::min(EditorTheme::px(menu_button_width), (available - 2.0f * gap) / 3.0f);
    const float group_width = button_width * 3.0f + gap * 2.0f;
    const float group_x = std::clamp(left + (window_width - group_width) * 0.5f,
        start.x, std::max(start.x, right - group_width));
    const float inset_y = EditorTheme::px(2.0f);
    const float height = ImGui::GetFrameHeight() - 2.0f * inset_y;
    ImGui::SetCursorScreenPos({group_x, start.y + inset_y});
    const auto action = draw_playback_buttons(state, has_scene, {button_width, height}, gap);

    const auto mode = playback_label(state);
    const char* text = i18n::text(mode.text);
    const ImVec2 text_size = ImGui::CalcTextSize(text);
    const float padding = EditorTheme::px(8.0f);
    const float badge_x = right - text_size.x - 2.0f * padding;
    if (badge_x >= group_x + group_width + padding) {
        const ImVec2 min{badge_x, start.y + inset_y};
        const ImVec2 max{right, min.y + height};
        auto* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(min, max, ImGui::GetColorU32(EditorTheme::color(Color::Raised)), height * 0.5f);
        draw->AddText({min.x + padding, min.y + (height - text_size.y) * 0.5f},
            ImGui::GetColorU32(EditorTheme::color(mode.color)), text);
    }
    return action;
}
} // namespace sentwin::editor
