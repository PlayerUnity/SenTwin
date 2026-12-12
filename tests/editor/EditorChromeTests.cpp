#include "editor/EditorBackgroundTasksPanel.h"
#include "editor/EditorI18n.h"
#include "editor/EditorPlaybackToolbar.h"
#include "editor/EditorTheme.h"

#include <imgui_internal.h>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace sentwin::editor;

void require(bool valid, const char* reason) {
    if (!valid) throw std::runtime_error(reason);
}

struct Context {
    Context() {
        ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.DisplaySize = {600, 300};
        io.DeltaTime = 1.0f / 60.0f;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        io.Fonts->AddFontDefault();
        auto& platform = ImGui::GetPlatformIO();
        platform.Renderer_TextureMaxWidth = platform.Renderer_TextureMaxHeight = 4096;
        EditorTheme::apply(1);
        i18n::set_locale(i18n::Locale::English);
    }
    ~Context() { ImGui::DestroyContext(); }
};

void playback_tests() {
    Context context;
    using Action = PlaybackToolbarAction;
    EditorPlayState state = EditorPlayState::Edit;
    float width = 440;
    Action action = Action::None;
    std::string text;
    ImRect step;
    const auto draw = [&] {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({width, EditorTheme::metrics().menu_toolbar_height});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1, 1});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {4, 3});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
        ImGui::Begin("Toolbar", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking);
        ImGui::PopStyleVar(3);
        ImGui::LogToBuffer();
        action = draw_playback_toolbar(state, true, "A very long scene name ## with a suffix in the toolbar", "");
        step = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        text = GImGui->LogBuffer.c_str();
        ImGui::LogFinish();
        ImGui::End();
        ImGui::Render();
    };
    const auto press = [&](ImVec2 point) {
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(point.x, point.y);
        draw();
        io.AddMouseButtonEvent(0, true);
        draw();
        const auto pressed = action;
        io.AddMouseButtonEvent(0, false);
        draw();
        return pressed;
    };

    draw(); draw();
    require(text.find("Editing") != std::string::npos, "Toolbar displays Edit state");
    require(text.find("## with a suffix") != std::string::npos, "Scene names are literal text, not ImGui IDs");
    state = EditorPlayState::Playing; draw();
    require(text.find("Playing") != std::string::npos, "Toolbar displays Play state");
    state = EditorPlayState::Paused; draw();
    require(text.find("Paused") != std::string::npos, "Toolbar displays Pause state");

    width = 90; state = EditorPlayState::Edit; draw(); draw();
    require(std::abs(step.Max.x - (width * 0.5f + 35.0f)) < 0.1f && step.Max.x < width,
        "Long scene title leaves the three controls centered and fully inside the narrow toolbar");
    require(text.find("scene name") == std::string::npos, "Narrow toolbar omits the scene title");
    require(press(step.GetCenter()) == Action::None, "Step is disabled in Edit");
    state = EditorPlayState::Playing; draw();
    require(press(step.GetCenter()) == Action::None, "Step is disabled while Playing");
    require(press({width * 0.5f - 25.0f, step.GetCenter().y}) == Action::TogglePlay,
        "Narrow Play control still sends the existing Stop intent while Playing");
    state = EditorPlayState::Paused; draw();
    require(press(step.GetCenter()) == Action::Step, "Paused toolbar sends one Step intent");
    require(press({width * 0.5f, step.GetCenter().y}) == Action::TogglePause, "Paused toolbar sends Resume intent");
}

void menu_bar_playback_tests() {
    Context context;
    EditorPlayState state = EditorPlayState::Paused;
    PlaybackToolbarAction action = PlaybackToolbarAction::None;
    ImRect step;
    float menu_end = 0.0f;
    ImRect menu_bar;
    const auto draw = [&] {
        ImGui::NewFrame();
        require(ImGui::BeginMainMenuBar(), "Main menu bar available");
        menu_bar = ImGui::GetCurrentWindow()->MenuBarRect();
        if (ImGui::BeginMenu("Menu")) {
            ImGui::MenuItem("File");
            ImGui::EndMenu();
        }
        menu_end = ImGui::GetCursorScreenPos().x;
        action = draw_menu_bar_playback(state, true);
        step = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        ImGui::EndMainMenuBar();
        ImGui::Render();
    };
    auto& io = ImGui::GetIO();
    for (float dpi : {1.0f, 1.5f}) {
        EditorTheme::apply(dpi);
        io.DisplaySize = {600 * dpi, 300 * dpi};
        draw(); draw();
        require(std::abs(step.Max.x - menu_bar.GetCenter().x - playback_menu_controls_width() * 0.5f) < 1.1f,
            "Menu playback is centered at different DPI scales");
        require(step.Min.y >= menu_bar.Min.y && step.Max.y <= menu_bar.Max.y,
            "Playback fits inside the menu row");
        io.DisplaySize.x = 165 * dpi;
        draw(); draw();
        require(step.Max.x - playback_menu_controls_width() >= menu_end - 1.1f &&
            step.Max.x <= menu_bar.Max.x, "Narrow menu does not overlap playback");
        io.DisplaySize.x = 115 * dpi;
        draw(); draw();
        require(step.GetWidth() > 0.0f && step.Max.x <= menu_bar.Max.x,
            "Menu controls shrink at the smallest width");
        const auto point = step.GetCenter();
        io.AddMousePosEvent(point.x, point.y);
        draw();
        io.AddMouseButtonEvent(0, true);
        draw();
        require(action == PlaybackToolbarAction::Step, "Menu Step preserves the existing playback intent");
        io.AddMouseButtonEvent(0, false);
        draw();
    }
}

void status_tests() {
    Context context;
    EditorBackgroundTasksPanel panel;
    bool tasks_open = false;
    int console_opens = 0;
    float width = 600;
    std::vector<EditorTaskViewModel> tasks, history;
    std::string recent_error, text;
    ScriptCompilationFeedback script;
    const auto draw = [&] {
        ImGui::GetIO().DisplaySize = {width, 300};
        ImGui::NewFrame();
        ImGui::LogToBuffer();
        panel.draw_status_bar(tasks, history.empty() ? tasks : history, {}, recent_error, &tasks_open, script,
            [&] { ++console_opens; }, {});
        text = GImGui->LogBuffer.c_str();
        ImGui::LogFinish();
        ImGui::Render();
    };
    const auto click_status = [&] {
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(20, 288);
        draw();
        io.AddMouseButtonEvent(0, true);
        draw();
        io.AddMouseButtonEvent(0, false);
        draw();
    };
    draw(); draw();
    require(text.find("Background Tasks") != std::string::npos && text.find("C# idle") == std::string::npos &&
        text.find("FPS") == std::string::npos && text.find('%') == std::string::npos,
        "Idle bar shows only the task entry");

    tasks = {
        {"chunks", EditorTaskType::ChunkLoad, {}, {}, EditorTaskState::Running, .25f},
        {"compile", EditorTaskType::ScriptCompilation, {}, {}, EditorTaskState::Running, .55f},
        {"import", EditorTaskType::ModelImport, {}, "E:/very long path/fixture.fbx", EditorTaskState::Running, .45f},
        {"build", EditorTaskType::PlayerBuild, {}, {}, EditorTaskState::Running, .80f},
    };
    const auto visible = [&](const char* expected) { return text.find(expected) != std::string::npos; };
    draw();
    require(visible("Player Build · Working") && !visible("%") && !visible("fixture.fbx"),
        "Build supersedes other tasks and stage estimates are not percentages");
    tasks.pop_back(); draw();
    require(visible("Model Import · Working") && !visible("45%"), "Import is prioritized and indeterminate");
    tasks.pop_back(); draw();
    require(visible("C# Script Compilation · Working") && !visible("55%"), "Compilation stage estimate is hidden");
    tasks.pop_back(); draw();
    require(visible("Chunk Load · 25%"), "Measured progress uses the selected task's actual fraction");
    tasks.front().progress_known = false; draw();
    require(visible("Chunk Load · Working"), "Unmeasured task shows activity");

    width = 82;
    tasks.push_back({"import", EditorTaskType::ModelImport, {}, {}, EditorTaskState::Failed, 0.0f, 0.0, "file could not be read"});
    tasks.push_back({"preview", EditorTaskType::AssetPreview, {}, {}, EditorTaskState::Failed, 0.0f, 0.0, "preview failed"});
    recent_error = "preview failed";
    require(primary_status_failure(tasks)->task_type == EditorTaskType::ModelImport, "Import failure outranks the preview failure");
    draw(); draw();
    require(visible("Error") && !visible("Working") && !visible("file could not be read"),
        "Narrow status bar retains the error affordance and hides secondary text");
    click_status();
    require(tasks_open, "Narrow error opens existing Background Tasks");
    script.failed = true; draw(); click_status();
    require(console_opens == 1, "Compilation failure opens the existing Console");
    script.failed = false;
    history = tasks;
    tasks.clear();
    width = 600;
    draw();
    require(visible("Background Tasks") && !visible("Failed"), "Resolved task history does not keep an idle error banner");
}
} // namespace

int main() {
    try {
        playback_tests();
        menu_bar_playback_tests();
        status_tests();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
