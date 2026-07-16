#include "EditorConsole.h"

#include "../core/Log.h"

#include <imgui.h>

void EditorConsole::draw() {
    ImGui::Begin("Console");

    if (ImGui::Button("Clear")) {
        Log::clear_editor_messages();
    }

    ImGui::SameLine();
    ImGui::Checkbox("Auto Scroll", &auto_scroll_);
    ImGui::Separator();

    ImGui::BeginChild("ConsoleLogRegion", ImVec2(0.0f, 0.0f), false);

    const std::vector<std::string> messages = Log::editor_messages();
    for (const std::string& message : messages) {
        ImVec4 color = ImGui::GetStyleColorVec4(ImGuiCol_Text);

        if (message.find("[error]") != std::string::npos) {
            color = ImVec4(1.0f, 0.35f, 0.35f, 1.0f);
        } else if (message.find("[warning]") != std::string::npos) {
            color = ImVec4(1.0f, 0.78f, 0.35f, 1.0f);
        } else if (message.find("[info]") != std::string::npos) {
            color = ImVec4(0.70f, 0.86f, 1.0f, 1.0f);
        }

        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::TextUnformatted(message.c_str());
        ImGui::PopStyleColor();
    }

    if (auto_scroll_ && ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
        ImGui::SetScrollHereY(1.0f);
    }

    ImGui::EndChild();
    ImGui::End();
}
