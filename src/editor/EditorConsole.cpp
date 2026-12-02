#include "EditorConsole.h"
#include "EditorTheme.h"
#include "EditorI18n.h"
#include "../platform/LinuxDesktop.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cstdio>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#endif

namespace {
bool same_message(const EditorLogMessage& a, const EditorLogMessage& b) {
    return a.level == b.level && a.category == b.category &&
        a.text == b.text && a.asset_uuid == b.asset_uuid &&
        a.game_object_id == b.game_object_id;
}

bool contains_case_insensitive(std::string_view text, std::string_view search) {
    if (search.empty()) return true;
    auto lower = [](unsigned char value) { return static_cast<char>(std::tolower(value)); };
    std::string haystack(text); std::string needle(search);
    std::transform(haystack.begin(), haystack.end(), haystack.begin(), lower);
    std::transform(needle.begin(), needle.end(), needle.begin(), lower);
    return haystack.find(needle) != std::string::npos;
}

enum class ConsoleIcon { Search, Log, Warning, Error };

void draw_console_icon(ImDrawList* draw, ImVec2 center, float size,
                       ConsoleIcon icon, ImU32 color) {
    const float radius = size * 0.34f;
    if (icon == ConsoleIcon::Search) {
        draw->AddCircle({center.x - size * 0.08f, center.y - size * 0.08f},
            size * 0.25f, color, 16, std::max(1.0f, size * 0.10f));
        draw->AddLine({center.x + size * 0.10f, center.y + size * 0.10f},
            {center.x + size * 0.31f, center.y + size * 0.31f}, color,
            std::max(1.0f, size * 0.11f));
    } else if (icon == ConsoleIcon::Log) {
        draw->AddCircle(center, radius, color, 16, std::max(1.0f, size * 0.09f));
        draw->AddCircleFilled({center.x, center.y - size * 0.12f}, size * 0.055f, color);
        draw->AddLine({center.x, center.y}, {center.x, center.y + size * 0.20f},
            color, std::max(1.0f, size * 0.09f));
    } else if (icon == ConsoleIcon::Warning) {
        const ImVec2 top{center.x, center.y - radius};
        const ImVec2 left{center.x - radius * 0.92f, center.y + radius * 0.72f};
        const ImVec2 right{center.x + radius * 0.92f, center.y + radius * 0.72f};
        draw->AddTriangle(top, right, left, color, std::max(1.0f, size * 0.09f));
        draw->AddLine({center.x, center.y - size * 0.14f},
            {center.x, center.y + size * 0.08f}, color, std::max(1.0f, size * 0.08f));
        draw->AddCircleFilled({center.x, center.y + size * 0.20f}, size * 0.045f, color);
    } else {
        draw->AddCircle(center, radius, color, 16, std::max(1.0f, size * 0.09f));
        draw->AddLine({center.x - size * 0.16f, center.y - size * 0.16f},
            {center.x + size * 0.16f, center.y + size * 0.16f}, color,
            std::max(1.0f, size * 0.09f));
        draw->AddLine({center.x + size * 0.16f, center.y - size * 0.16f},
            {center.x - size * 0.16f, center.y + size * 0.16f}, color,
            std::max(1.0f, size * 0.09f));
    }
}

bool flat_toggle_button(const char* id, const char* label, bool active) {
    const ImVec2 text_size = ImGui::CalcTextSize(label);
    const ImVec2 button_size{
        text_size.x + EditorTheme::px(12.0f), ImGui::GetFrameHeight()};
    const ImVec2 top_left = ImGui::GetCursorScreenPos();
    ImGui::PushID(id);
    ImGui::InvisibleButton("##ConsoleToggle", button_size);
    const bool pressed = ImGui::IsItemClicked();
    const bool hovered = ImGui::IsItemHovered();
    const bool held = ImGui::IsItemActive();
    ImGui::PopID();

    const ImU32 text = ImGui::GetColorU32(active ? ImGuiCol_Text : ImGuiCol_TextDisabled);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 bottom_right{
        top_left.x + button_size.x, top_left.y + button_size.y};

    const auto background = held ? EditorTheme::ColorToken::ControlActive :
        active ? EditorTheme::ColorToken::Selection :
        hovered ? EditorTheme::ColorToken::Hover : EditorTheme::ColorToken::Control;
    draw->AddRectFilled(top_left, bottom_right,
        ImGui::GetColorU32(EditorTheme::color(background)),
        ImGui::GetStyle().FrameRounding);
    if (hovered || held) {
        draw->AddRect(top_left,
            bottom_right,
            ImGui::GetColorU32(ImGuiCol_Border),
            ImGui::GetStyle().FrameRounding, 0, 1.0f);
    }
    draw->AddText(
        {top_left.x + (button_size.x - text_size.x) * 0.5f,
         top_left.y + (button_size.y - text_size.y) * 0.5f},
        text, label);
    return pressed;
}
} // namespace

void EditorConsoleModel::append(EditorLogMessage message, bool fold_repeated) {
    if (fold_repeated) {
        const auto found = std::find_if(entries_.rbegin(), entries_.rend(),
            [&message](const auto& entry) { return same_message(entry.message, message); });
        if (found != entries_.rend()) {
            found->message.time = std::move(message.time);
            ++found->repeat_count;
            return;
        }
    }
    entries_.push_back({std::move(message), 1});
    if (entries_.size() > capacity_) {
        const size_t remove_count = std::min<size_t>(
            std::max<size_t>(capacity_ / 10, 1), entries_.size());
        entries_.erase(entries_.begin(), entries_.begin() + remove_count);
    }
}

std::vector<const EditorConsoleEntry*> EditorConsoleModel::filtered(
    bool info, bool warning, bool error, std::string_view search) const {
    std::vector<const EditorConsoleEntry*> result;
    for (const auto& entry : entries_) {
        const bool level_visible =
            (entry.message.level == EditorLogLevel::Info && info) ||
            (entry.message.level == EditorLogLevel::Warning && warning) ||
            (entry.message.level == EditorLogLevel::Error && error);
        if (level_visible &&
            (contains_case_insensitive(entry.message.text, search) ||
             contains_case_insensitive(entry.message.category, search)))
            result.push_back(&entry);
    }
    return result;
}

size_t EditorConsoleModel::count(EditorLogLevel level) const {
    return static_cast<size_t>(std::count_if(entries_.begin(), entries_.end(),
        [level](const EditorConsoleEntry& entry) { return entry.message.level == level; }));
}

const EditorConsoleEntry* EditorConsoleModel::find(uint64_t sequence) const {
    const auto found = std::find_if(entries_.begin(), entries_.end(),
        [sequence](const EditorConsoleEntry& entry) {
            return entry.message.sequence == sequence;
        });
    return found == entries_.end() ? nullptr : &*found;
}

void EditorConsole::draw(
    const LocateAssetCallback& locate_asset,
    const LocateObjectCallback& locate_object,
    std::span<const sentwin::editor::ScriptCompileDiagnostic> diagnostics,
    const OpenScriptCallback& open_script) {
    bool received_messages = false;
    bool received_error = false;
    if (!paused_) {
        for (EditorLogMessage& message : Log::consume_editor_messages(128)) {
            received_error |= message.level == EditorLogLevel::Error;
            model_.append(std::move(message), fold_repeated_);
            received_messages = true;
        }
    }
    if (received_error && error_pause_) paused_ = true;
    if (received_messages && follow_tail_)
        scroll_to_bottom_ = true;

    const bool reveal_scripts = reveal_scripts_;
    reveal_scripts_ = false;
    if (reveal_scripts) ImGui::SetNextWindowFocus();
    ImGui::Begin(sentwin::editor::i18n::window("Console"));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
        EditorTheme::size(6.0f, 3.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
        EditorTheme::size(6.0f, 3.0f));
    if (flat_toggle_button("ConsoleClear", sentwin::editor::i18n::text("Clear"), false)) {
        model_.clear(); Log::clear_editor_messages(); selected_sequence_ = 0;
    }
    ImGui::SameLine();
    if (flat_toggle_button("ConsoleCollapse", sentwin::editor::i18n::text("Collapse"), fold_repeated_))
        fold_repeated_ = !fold_repeated_;
    ImGui::SameLine();
    if (flat_toggle_button("ConsoleErrorPause", sentwin::editor::i18n::text("Error Pause"), error_pause_))
        error_pause_ = !error_pause_;
    ImGui::SameLine();
    if (flat_toggle_button("ConsolePause", sentwin::editor::i18n::text(paused_ ? "Resume" : "Pause"), paused_))
        paused_ = !paused_;
    const float segment_width = EditorTheme::px(56.0f);
    const float gap = EditorTheme::px(3.0f);
    const float filters_width = segment_width * 3.0f + gap * 2.0f;
    const float desired_search_width = EditorTheme::metrics().search_width;
    const float right_group_width = desired_search_width + filters_width + EditorTheme::px(6.0f);
    const float right_group_x = ImGui::GetWindowContentRegionMax().x - right_group_width;
    ImGui::SameLine();
    const float minimum_right_x = ImGui::GetCursorPosX();
    const float actual_right_x = std::max(minimum_right_x, right_group_x);
    ImGui::SetCursorPosX(actual_right_x);
    const float search_width = std::max(EditorTheme::px(90.0f),
        ImGui::GetWindowContentRegionMax().x - actual_right_x - filters_width - EditorTheme::px(6.0f));
    ImGui::SetNextItemWidth(search_width);
    const ImVec2 search_position = ImGui::GetCursorScreenPos();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
        {EditorTheme::px(24.0f), EditorTheme::px(3.0f)});
    ImGui::InputText("##ConsoleSearch", search_, sizeof(search_));
    ImGui::PopStyleVar();
    draw_console_icon(ImGui::GetWindowDrawList(),
        {search_position.x + EditorTheme::px(12.0f),
         search_position.y + ImGui::GetFrameHeight() * 0.5f},
        EditorTheme::px(13.0f), ConsoleIcon::Search,
        ImGui::ColorConvertFloat4ToU32(EditorTheme::color(EditorTheme::ColorToken::TextMuted)));

    auto filter_button = [&](const char* id, ConsoleIcon icon, size_t count,
                             bool& enabled, EditorTheme::ColorToken token) {
        const ImVec2 button_size{segment_width, ImGui::GetFrameHeight()};
        ImGui::PushID(id);
        const ImVec2 position = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##Severity", button_size);
        if (ImGui::IsItemClicked()) enabled = !enabled;
        const ImVec4 level_color = EditorTheme::color(token);
        ImVec4 background = EditorTheme::color(EditorTheme::ColorToken::Surface);
        if (enabled) {
            const ImVec4 raised = EditorTheme::color(EditorTheme::ColorToken::Raised);
            background = {
                raised.x * 0.48f + level_color.x * 0.52f,
                raised.y * 0.48f + level_color.y * 0.52f,
                raised.z * 0.48f + level_color.z * 0.52f,
                1.0f};
        }
        if (ImGui::IsItemHovered()) {
            const ImVec4 hover = EditorTheme::color(EditorTheme::ColorToken::Hover);
            background = {
                background.x * 0.72f + hover.x * 0.28f,
                background.y * 0.72f + hover.y * 0.28f,
                background.z * 0.72f + hover.z * 0.28f,
                1.0f};
        }
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(position, {position.x + button_size.x, position.y + button_size.y},
            ImGui::ColorConvertFloat4ToU32(background), EditorTheme::px(3.0f));
        ImVec4 icon_color = enabled ? EditorTheme::color(EditorTheme::ColorToken::Text) :
            EditorTheme::color(EditorTheme::ColorToken::TextMuted);
        if (!enabled) icon_color.w = 0.42f;
        draw_console_icon(draw,
            {position.x + EditorTheme::px(17.0f), position.y + button_size.y * 0.5f},
            EditorTheme::px(14.0f), icon, ImGui::ColorConvertFloat4ToU32(icon_color));
        char count_text[16];
        if (count > 999) std::snprintf(count_text, sizeof(count_text), "999+");
        else std::snprintf(count_text, sizeof(count_text), "%zu", count);
        draw->AddText({position.x + EditorTheme::px(31.0f),
                       position.y + (button_size.y - ImGui::GetTextLineHeight()) * 0.5f},
            ImGui::ColorConvertFloat4ToU32(icon_color), count_text);
        ImGui::PopID();
    };
    ImGui::SameLine(0.0f, EditorTheme::px(6.0f));
    filter_button("Info", ConsoleIcon::Log, model_.count(EditorLogLevel::Info), show_info_, EditorTheme::ColorToken::Info);
    ImGui::SameLine(0.0f, gap);
    filter_button("Warn", ConsoleIcon::Warning, model_.count(EditorLogLevel::Warning), show_warning_, EditorTheme::ColorToken::Warning);
    ImGui::SameLine(0.0f, gap);
    filter_button("Error", ConsoleIcon::Error, model_.count(EditorLogLevel::Error), show_error_, EditorTheme::ColorToken::Error);
    ImGui::PopStyleVar(2);

    if (ImGui::BeginPopupContextWindow("ConsoleOptions",
        ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
        if (ImGui::MenuItem(sentwin::editor::i18n::text("Open Full Log"))) {
#ifdef _WIN32
            ShellExecuteW(nullptr, L"open", Log::trace_log_path().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#elif defined(__linux__)
            sentwin::platform::linux_desktop::open(Log::trace_log_path());
#endif
        }
        if (ImGui::MenuItem(sentwin::editor::i18n::text("Copy Log Path")))
            ImGui::SetClipboardText(Log::trace_log_path().string().c_str());
        ImGui::EndPopup();
    }
    ImGui::Separator();

    if (!diagnostics.empty()) {
        if (reveal_scripts) ImGui::SetNextItemOpen(true);
        if (EditorTheme::section_header(sentwin::editor::i18n::text("C# diagnostics"))) {
            ImGui::BeginChild("ScriptDiagnostics", {0.0f, std::min(EditorTheme::px(150.0f),
                ImGui::GetContentRegionAvail().y * 0.45f)}, ImGuiChildFlags_Borders);
            for (std::size_t index = 0; index < diagnostics.size(); ++index) {
                const auto& diagnostic = diagnostics[index];
                ImGui::PushID(static_cast<int>(index));
                if (open_script && (!diagnostic.path.empty() || !diagnostic.asset_uuid.empty())) {
                    if (ImGui::SmallButton(sentwin::editor::i18n::text("Open Source"))) open_script(diagnostic);
                    ImGui::SameLine();
                }
                const auto path_utf8 = diagnostic.path.generic_u8string();
                ImGui::TextWrapped("%s(%d,%d): %s %s: %s",
                    reinterpret_cast<const char*>(path_utf8.c_str()), diagnostic.line, diagnostic.column,
                    diagnostic.severity.c_str(), diagnostic.error_code.c_str(), diagnostic.message.c_str());
                ImGui::PopID();
            }
            ImGui::EndChild();
        }
    }
    const auto visible = model_.filtered(
        show_info_, show_warning_, show_error_, search_);
    const EditorConsoleEntry* selected = model_.find(selected_sequence_);
    if (!selected) selected_sequence_ = 0;
    const bool has_detail = selected_sequence_ != 0;
    const float splitter_height = EditorTheme::px(4.0f);
    const float available_height = ImGui::GetContentRegionAvail().y;
    if (has_detail)
        detail_height_ = std::clamp(detail_height_, EditorTheme::px(48.0f),
            std::max(EditorTheme::px(48.0f), available_height - EditorTheme::px(64.0f)));
    const float list_height = has_detail ?
        std::max(EditorTheme::px(40.0f), available_height - detail_height_ - splitter_height) : 0.0f;

    
    
    ImGui::BeginChild(
        "ConsoleLogRegion", {0.0f, list_height}, ImGuiChildFlags_Borders);
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(visible.size()), EditorTheme::px(22.0f));
    while (clipper.Step()) for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index) {
        const EditorConsoleEntry* entry = visible[static_cast<size_t>(index)];
        const EditorLogMessage& message = entry->message;
        ImVec4 color = ImGui::GetStyleColorVec4(ImGuiCol_Text);
        if (message.level == EditorLogLevel::Error) color = EditorTheme::color(EditorTheme::ColorToken::Error);
        else if (message.level == EditorLogLevel::Warning) color = EditorTheme::color(EditorTheme::ColorToken::Warning);
        ImGui::PushID(static_cast<int>(message.sequence));
        const ImVec2 row_min = ImGui::GetCursorScreenPos();
        if (index % 2) ImGui::GetWindowDrawList()->AddRectFilled(row_min,
            {row_min.x + ImGui::GetContentRegionAvail().x, row_min.y + EditorTheme::px(22.0f)},
            ImGui::ColorConvertFloat4ToU32(EditorTheme::color(EditorTheme::ColorToken::RowAlternate)));
        ImGui::PushStyleColor(ImGuiCol_Header, EditorTheme::color(EditorTheme::ColorToken::Selection));
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        std::string first_line = message.text.substr(0, message.text.find('\n'));
        std::string row = message.time + "  [" + message.category + "]  " + first_line;
        if (ImGui::Selectable(row.c_str(), selected_sequence_ == message.sequence,
            ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick,
            {0.0f, EditorTheme::px(22.0f)})) {
            selected_sequence_ = message.sequence;
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                if (!message.asset_uuid.empty() && locate_asset) locate_asset(message.asset_uuid);
                if (!message.game_object_id.empty() && locate_object) locate_object(message.game_object_id);
            }
        }
        if (entry->repeat_count > 1) {
            ImGui::SameLine(ImGui::GetContentRegionAvail().x - EditorTheme::px(28.0f));
            ImGui::TextDisabled("%u", entry->repeat_count);
        }
        if (ImGui::BeginPopupContextItem("ConsoleMessageContext")) {
            if (ImGui::MenuItem("Copy")) ImGui::SetClipboardText(message.text.c_str());
            if (!message.asset_uuid.empty() && ImGui::MenuItem("Locate Asset") && locate_asset) locate_asset(message.asset_uuid);
            if (!message.game_object_id.empty() && ImGui::MenuItem("Locate Object") && locate_object) locate_object(message.game_object_id);
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(2); ImGui::PopID();
    }
    if (scroll_to_bottom_ && !visible.empty()) {
        ImGui::SetScrollHereY(1.0f);
        scroll_to_bottom_ = false;
    }
    const float scroll_max = ImGui::GetScrollMaxY();
    follow_tail_ = scroll_max <= 0.0f ||
        (scroll_max - ImGui::GetScrollY()) <= EditorTheme::px(2.0f);
    ImGui::EndChild();

    selected = model_.find(selected_sequence_);
    if (selected) {
        ImGui::InvisibleButton("##ConsoleSplitter", {-1.0f, splitter_height});
        if (ImGui::IsItemHovered() || ImGui::IsItemActive())
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
        if (ImGui::IsItemActive()) {
            detail_height_ = std::max(EditorTheme::px(48.0f),
                detail_height_ - ImGui::GetIO().MouseDelta.y);
        }
        const auto& message = selected->message;
        ImGui::BeginChild("ConsoleDetail", {0.0f, 0.0f}, ImGuiChildFlags_Borders);
        ImGui::TextColored(message.level == EditorLogLevel::Error ? EditorTheme::color(EditorTheme::ColorToken::Error) :
            message.level == EditorLogLevel::Warning ? EditorTheme::color(EditorTheme::ColorToken::Warning) :
            EditorTheme::color(EditorTheme::ColorToken::Info), "%s  [%s]", message.time.c_str(), message.category.c_str());
        ImGui::Separator();
        ImGui::TextWrapped("%s", message.text.c_str());
        if (!message.source_file.empty()) {
            ImGui::Spacing(); ImGui::TextDisabled("%s:%u", message.source_file.c_str(), message.source_line);
        }
        ImGui::EndChild();
    }
    ImGui::End();
}
