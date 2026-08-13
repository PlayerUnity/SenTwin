#include "HubPlatform.h"

#include "../core/Utf8Path.h"
#include "../platform/window/GlfwWindow.h"
#include "HubTheme.h"
#include "HubLocalization.h"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include <algorithm>
#include <cstring>
#include <chrono>
#include <ctime>
#include <functional>
#include <iostream>
#include <memory>
#include <unordered_map>

#ifdef _WIN32
#include <GL/gl.h>
#else
#include <GL/gl.h>
#endif

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

namespace nexus::hub {

namespace {

HubLanguage g_hub_language = HubLanguage::ZhCN;
const char* hub_text(HubTextId id) {
    return HubLocalizationCatalog::text(g_hub_language, id).data();
}

std::string format_last_opened(int64_t milliseconds) {
    if (milliseconds <= 0) return "-";
    const std::time_t value = static_cast<std::time_t>(milliseconds / 1000);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &value);
#else
    localtime_r(&value, &local);
#endif
    char text[32]{};
    std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M", &local);
    return text;
}

std::string localized_template_name(
    const ProjectTemplateInfo& project_template) {
    if (project_template.template_id == "Empty" ||
        project_template.display_name == "Empty")
        return "空项目";
    return project_template.display_name.empty()
        ? project_template.template_id
        : project_template.display_name;
}

void draw_project_card_grid(
    const HubUiFrame& frame, HubUiActions& actions) {
    static std::unordered_map<std::string, float> hover_animation;
    const size_t count = frame.projects ? frame.projects->size() : 0;
    ImGui::BeginChild("##ProjectCardGrid", {0.0f, 0.0f}, false);
    // Reserve the full hover-lift distance so the first row never clips
    // against the grid's top boundary while animating upward.
    ImGui::Dummy({0.0f, HubTheme::px(6.0f)});
    const float gap = HubTheme::px(14.0f);
    const float available = ImGui::GetContentRegionAvail().x;
    const int columns = std::clamp(
        static_cast<int>((available + gap) /
            (HubTheme::px(300.0f) + gap)), 1, 3);
    const float width = (available - gap * (columns - 1)) / columns;
    const float height = HubTheme::px(236.0f);
    const ImVec4 accents[] = {
        {0.12f, 0.52f, 1.0f, 1.0f}, {0.66f, 0.32f, 0.94f, 1.0f},
        {0.22f, 0.78f, 0.38f, 1.0f}, {0.96f, 0.36f, 0.58f, 1.0f},
        {0.98f, 0.58f, 0.08f, 1.0f}, {0.05f, 0.78f, 0.88f, 1.0f}};

    for (size_t index = 0; index < count; ++index) {
        const auto& project = (*frame.projects)[index];
        const bool selected = project.project_uuid == frame.selected_project_uuid;
        float& hover_amount = hover_animation[project.project_uuid];
        hover_amount = std::clamp(hover_amount, 0.0f, 1.0f);
        const float lift = HubTheme::px(6.0f) * hover_amount;
        const ImVec4 accent = accents[std::hash<std::string>{}(
            project.project_uuid) % 6u];
        ImGui::PushID(project.project_uuid.c_str());
        ImGui::BeginGroup();
        const ImVec2 card_layout_position = ImGui::GetCursorPos();
        ImGui::SetCursorPos({
            card_layout_position.x,
            card_layout_position.y - lift});
        ImGui::PushStyleColor(ImGuiCol_ChildBg, selected
            ? ImVec4{0.035f, 0.105f, 0.19f, 1.0f}
            : !HubTheme::dark() ? ImVec4{0.94f, 0.955f, 0.98f, 1.0f} : ImVec4{
                0.045f + 0.025f * hover_amount,
                0.075f + 0.045f * hover_amount,
                0.115f + 0.070f * hover_amount,
                1.0f});
        ImGui::PushStyleColor(ImGuiCol_Border, selected
            ? ImVec4{0.08f, 0.55f, 1.0f, 1.0f}
            : ImVec4{
                0.13f + 0.09f * hover_amount,
                0.20f + 0.09f * hover_amount,
                0.28f + 0.09f * hover_amount,
                1.0f});
        ImGui::BeginChild("##Card", {width, height}, ImGuiChildFlags_Borders,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 cursor = ImGui::GetCursorScreenPos();
        const ImVec2 center{
            cursor.x + HubTheme::px(25.0f),
            cursor.y + HubTheme::px(25.0f)};
        draw->AddCircleFilled(center, HubTheme::px(23.0f),
            ImGui::ColorConvertFloat4ToU32(
                {accent.x * .25f, accent.y * .25f, accent.z * .25f, 1.0f}));
        draw->AddRect(
            {center.x - HubTheme::px(8), center.y - HubTheme::px(8)},
            {center.x + HubTheme::px(8), center.y + HubTheme::px(8)},
            ImGui::ColorConvertFloat4ToU32(accent), HubTheme::px(2), 0,
            HubTheme::px(2));
        ImGui::Dummy({HubTheme::px(54), HubTheme::px(48)});
        ImGui::SameLine();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + HubTheme::px(10));
        ImGui::TextUnformatted(project.project_name.c_str());
        ImGui::SameLine(ImGui::GetContentRegionMax().x - HubTheme::px(30));
        if (ImGui::SmallButton("•••")) ImGui::OpenPopup("CardMenu");
        ImGui::Separator();

        const std::string path = core::path_to_utf8(project.project_file);
        ImGui::TextDisabled("路径"); ImGui::SameLine(HubTheme::px(76));
        ImGui::TextDisabled("%s", path.c_str());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", path.c_str());
        ImGui::TextDisabled("版本"); ImGui::SameLine(HubTheme::px(76));
        ImGui::TextUnformatted(project.engine_version.c_str());
        ImGui::TextDisabled("最近打开"); ImGui::SameLine(HubTheme::px(76));
        const std::string opened = format_last_opened(project.last_opened_time);
        ImGui::TextDisabled("%s", opened.c_str());
        ImGui::TextDisabled("状态"); ImGui::SameLine(HubTheme::px(76));
        const char* state = "等待验证";
        ImVec4 state_color{0.18f, 0.55f, 1.0f, 1.0f};
        if (!project.path_available) {
            state = "路径失效"; state_color = {0.98f, 0.65f, 0.12f, 1.0f};
        } else if (project.validation_state == HubProjectValidationState::Validating) {
            state = "验证中";
        } else if (project.validation_state == HubProjectValidationState::Valid) {
            state = "就绪"; state_color = {0.25f, 0.85f, 0.42f, 1.0f};
        } else if (project.validation_state == HubProjectValidationState::Invalid) {
            state = "无效"; state_color = {0.95f, 0.34f, 0.30f, 1.0f};
        }
        ImGui::TextColored(state_color, "●  %s", state);

        ImGui::SetCursorPosY(height - HubTheme::px(52));
        ImGui::SetCursorPosX(width - HubTheme::px(102));
        ImGui::BeginDisabled(!project.path_available);
        if (ImGui::Button("打开", {HubTheme::px(82), HubTheme::px(32)}))
            actions.open_project_uuid = project.project_uuid;
        ImGui::EndDisabled();
        if (ImGui::BeginPopup("CardMenu")) {
            ImGui::BeginDisabled(!project.path_available);
            if (ImGui::MenuItem("打开")) actions.open_project_uuid = project.project_uuid;
            ImGui::EndDisabled();
            if (ImGui::MenuItem("在资源管理器中显示"))
                actions.show_in_explorer_uuid = project.project_uuid;
            if (ImGui::MenuItem("复制路径"))
                actions.copy_project_path_uuid = project.project_uuid;
            if (!project.path_available && ImGui::MenuItem("重新定位项目..."))
                actions.locate_project_uuid = project.project_uuid;
            ImGui::Separator();
            if (ImGui::MenuItem("从列表移除"))
                actions.remove_from_list_uuid = project.project_uuid;
            ImGui::EndPopup();
        }
        const bool card_hovered = ImGui::IsWindowHovered();
        if (card_hovered && !ImGui::IsAnyItemHovered() &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            actions.selected_project_uuid = project.project_uuid;
        if (card_hovered && project.path_available &&
            ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            actions.open_project_uuid = project.project_uuid;
        ImGui::EndChild();
        ImGui::PopStyleColor(2);
        const float target = card_hovered ? 1.0f : 0.0f;
        const float animation_speed = card_hovered ? 14.0f : 10.0f;
        hover_amount += (target - hover_amount) * std::min(
            1.0f, ImGui::GetIO().DeltaTime * animation_speed);
        ImGui::SetCursorPos(card_layout_position);
        ImGui::Dummy({width, height});
        ImGui::EndGroup();
        ImGui::PopID();
        if ((index + 1) % static_cast<size_t>(columns) != 0)
            ImGui::SameLine(0.0f, gap);
    }
    ImGui::EndChild();
}

void draw_hub_home(const HubUiFrame& frame, bool& open_projects) {
    ImGui::BeginChild("##HomeScroll", {0.0f, 0.0f}, false,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    const float available_height = ImGui::GetContentRegionAvail().y;
    const float section_gap = HubTheme::px(8.0f);
    const float hero_height = std::clamp(
        available_height * 0.36f,
        HubTheme::px(150.0f), HubTheme::px(230.0f));
    const float summary_height = std::clamp(
        available_height * 0.16f,
        HubTheme::px(76.0f), HubTheme::px(98.0f));
    const float topics_height = std::max(
        HubTheme::px(110.0f),
        available_height - hero_height - summary_height - section_gap * 2.0f);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, HubTheme::dark()
        ? ImVec4{0.025f, 0.055f, 0.105f, 1.0f}
        : ImVec4{0.88f, 0.92f, 0.97f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4{0.15f, 0.23f, 0.34f, 1.0f});
    ImGui::BeginChild("##HomeHero", {0.0f, hero_height},
        ImGuiChildFlags_Borders);
    const ImVec2 hero_min = ImGui::GetWindowPos();
    const ImVec2 hero_max{hero_min.x + ImGui::GetWindowSize().x,
                          hero_min.y + ImGui::GetWindowSize().y};
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilledMultiColor(hero_min, hero_max,
        IM_COL32(4, 16, 35, 255), IM_COL32(7, 42, 91, 255),
        IM_COL32(5, 26, 55, 255), IM_COL32(4, 14, 31, 255));
    // Reserved banner artwork area. Replace this draw region with a loaded
    // editor resource texture when the final Hub artwork is available.
    const ImVec2 artwork_min{hero_min.x + ImGui::GetWindowSize().x * 0.55f,
                             hero_min.y + HubTheme::px(18.0f)};
    const ImVec2 artwork_max{hero_max.x - HubTheme::px(18.0f),
                             hero_max.y - HubTheme::px(18.0f)};
    draw->AddRectFilled(artwork_min, artwork_max, IM_COL32(8, 38, 78, 150),
        HubTheme::px(10.0f));
    draw->AddText({artwork_min.x + HubTheme::px(18.0f),
                   artwork_min.y + HubTheme::px(18.0f)},
        IM_COL32(90, 145, 205, 180), "BANNER IMAGE PLACEHOLDER");
    ImGui::SetCursorPos({HubTheme::px(34.0f), HubTheme::px(28.0f)});
    ImGui::TextUnformatted("Nexus Hub 面向数字孪生与国产引擎");
    ImGui::SetCursorPosX(HubTheme::px(34.0f));
    ImGui::TextUnformatted("替代的三维平台");
    ImGui::Dummy({0.0f, HubTheme::px(12.0f)});
    ImGui::SetCursorPosX(HubTheme::px(34.0f));
    ImGui::TextDisabled("提供一体化的项目管理、编辑器启动、资源与工具链支持，");
    ImGui::SetCursorPosX(HubTheme::px(34.0f));
    ImGui::TextDisabled("助力团队高效构建与交付数字孪生应用。");
    ImGui::SetCursorPos({
        HubTheme::px(34.0f),
        std::max(HubTheme::px(118.0f), hero_height - HubTheme::px(42.0f))});
    ImGui::TextColored({0.22f, 0.84f, 0.96f, 1.0f},
        "│  数字孪生驱动 · 国产引擎替代 · 开放生态协同");
    ImGui::EndChild();
    ImGui::PopStyleColor(2);

    ImGui::Dummy({0.0f, section_gap - ImGui::GetStyle().ItemSpacing.y});
    const float gap = HubTheme::px(12.0f);
    const float summary_width =
        (ImGui::GetContentRegionAvail().x - gap * 2.0f) / 3.0f;
    const size_t project_count = frame.projects ? frame.projects->size() : 0;
    const char* recent_name = project_count > 0
        ? (*frame.projects)[0].project_name.c_str() : "暂无";
    const struct Summary { const char* title; std::string value; std::string detail; }
        summaries[] = {
            {"最近项目", std::to_string(project_count) + " 个",
             std::string("最近打开：") + recent_name},
            {"已安装版本", "1 个版本",
             std::string("当前版本：") + frame.hub_version},
            {"存储占用", "-- GB", "项目与资源占用（待接入）"}};
    for (int index = 0; index < 3; ++index) {
        ImGui::PushID(index);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, HubTheme::dark()
            ? ImVec4{0.035f, 0.075f, 0.13f, 1.0f}
            : ImVec4{0.94f, 0.96f, 0.985f, 1.0f});
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4{0.05f, 0.43f, 0.83f, 1.0f});
        ImGui::BeginChild("##Summary", {summary_width, summary_height},
            ImGuiChildFlags_Borders);
        ImGui::TextColored({0.20f, 0.60f, 1.0f, 1.0f}, "[ 图标 ]");
        ImGui::SameLine(); ImGui::TextUnformatted(summaries[index].title);
        ImGui::SetCursorPosX(HubTheme::px(82.0f));
        ImGui::TextUnformatted(summaries[index].value.c_str());
        ImGui::SetCursorPosX(HubTheme::px(82.0f));
        ImGui::TextDisabled("%s", summaries[index].detail.c_str());
        if (index == 0) {
            ImGui::SameLine(ImGui::GetContentRegionMax().x - HubTheme::px(30.0f));
            if (ImGui::SmallButton(">")) open_projects = true;
        }
        ImGui::EndChild();
        ImGui::PopStyleColor(2);
        ImGui::PopID();
        if (index != 2) ImGui::SameLine(0.0f, gap);
    }

    ImGui::Dummy({0.0f, section_gap - ImGui::GetStyle().ItemSpacing.y});
    ImGui::PushStyleColor(ImGuiCol_ChildBg, HubTheme::dark()
        ? ImVec4{0.025f, 0.052f, 0.09f, 1.0f}
        : ImVec4{0.93f, 0.95f, 0.98f, 1.0f});
    ImGui::BeginChild("##Topics", {0.0f, topics_height},
        ImGuiChildFlags_Borders,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::TextUnformatted("平台能力与专题");
    ImGui::SameLine();
    ImGui::TextDisabled("了解平台能力、技术路线与生态");
    ImGui::Dummy({0.0f, HubTheme::px(8.0f)});
    const char* topics[][2] = {
        {"平台定位", "面向数字孪生与国产引擎替代的三维平台"},
        {"核心能力", "项目管理、编辑器启动与资源管理能力"},
        {"技术路线", "基于 Vulkan 的渲染与工具链架构"},
        {"应用场景", "工业可视化、城市数字孪生与仿真"},
        {"建设目标", "构建长期可演进的国产化工程体系"},
        {"版本规划", "阶段化演进与完整功能生态"},
        {"生态建设", "开放协作、插件市场与示例工程"},
        {"文档中心", "开发指南、API 文档与最佳实践"}};
    const float topic_gap = HubTheme::px(9.0f);
    const float topic_width =
        (ImGui::GetContentRegionAvail().x - topic_gap * 3.0f) / 4.0f;
    const float topic_header_height = ImGui::GetCursorPosY();
    const float topic_height = std::max(
        HubTheme::px(66.0f),
        (topics_height - topic_header_height -
         ImGui::GetStyle().WindowPadding.y - topic_gap) * 0.5f);
    for (int index = 0; index < 8; ++index) {
        ImGui::PushID(100 + index);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, HubTheme::dark()
            ? ImVec4{0.045f, 0.082f, 0.13f, 1.0f}
            : ImVec4{0.965f, 0.975f, 0.99f, 1.0f});
        ImGui::BeginChild("##Topic", {topic_width, topic_height},
            ImGuiChildFlags_Borders,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        const float icon_column_width = HubTheme::px(62.0f);
        const ImVec2 icon_min = ImGui::GetCursorScreenPos();
        const ImVec2 icon_max{
            icon_min.x + HubTheme::px(48.0f),
            icon_min.y + HubTheme::px(48.0f)};
        ImGui::GetWindowDrawList()->AddRectFilled(
            icon_min, icon_max, IM_COL32(8, 54, 100, 255),
            HubTheme::px(10.0f));
        ImGui::GetWindowDrawList()->AddText(
            {icon_min.x + HubTheme::px(10.0f),
             icon_min.y + HubTheme::px(15.0f)},
            IM_COL32(50, 164, 255, 255), "ICON");
        ImGui::Dummy({icon_column_width, HubTheme::px(52.0f)});
        ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::TextUnformatted(topics[index][0]);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() +
            topic_width - icon_column_width - HubTheme::px(28.0f));
        ImGui::TextDisabled("%s", topics[index][1]);
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopID();
        if (index % 4 != 3) ImGui::SameLine(0.0f, topic_gap);
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::EndChild();
}

void draw_hub_installs_legacy(const HubUiFrame& frame) {
    ImGui::BeginChild("##InstallsPage", {0.0f, 0.0f}, false,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImGui::TextUnformatted(hub_text(HubTextId::Installs));
    ImGui::TextDisabled("%s", hub_text(HubTextId::ManageNexusEditorVersionsAvailableToThis));
    ImGui::SameLine();
    const float button_width = HubTheme::px(126.0f);
    const float buttons_width = button_width * 2.0f +
        ImGui::GetStyle().ItemSpacing.x;
    ImGui::SetCursorPosX(std::max(
        ImGui::GetCursorPosX(),
        ImGui::GetContentRegionMax().x - buttons_width));
    ImGui::BeginDisabled();
    ImGui::Button(hub_text(HubTextId::Locate),
        {button_width, HubTheme::px(34.0f)});
    ImGui::SameLine();
    ImGui::Button(hub_text(HubTextId::InstallEditor),
        {button_width, HubTheme::px(34.0f)});
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", hub_text(HubTextId::EditorPackagesAndDownloadServiceAreNot));

    ImGui::Dummy({0.0f, HubTheme::px(16.0f)});
    ImGui::SeparatorText(hub_text(HubTextId::InstalledVersions));
    ImGui::Dummy({0.0f, HubTheme::px(6.0f)});

    std::error_code file_error;
    const bool editor_available = std::filesystem::is_regular_file(
        frame.editor_executable, file_error);
    const uintmax_t editor_size = editor_available
        ? std::filesystem::file_size(frame.editor_executable, file_error)
        : 0;
    const float card_height = HubTheme::px(112.0f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, HubTheme::dark()
        ? ImVec4{0.035f, 0.068f, 0.11f, 1.0f}
        : ImVec4{0.95f, 0.965f, 0.985f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_Border, editor_available
        ? ImVec4{0.10f, 0.32f, 0.53f, 1.0f}
        : ImVec4{0.48f, 0.25f, 0.12f, 1.0f});
    ImGui::BeginChild("##InstalledEditor", {0.0f, card_height},
        ImGuiChildFlags_Borders,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    const ImVec2 badge_min = ImGui::GetCursorScreenPos();
    const ImVec2 badge_max{
        badge_min.x + HubTheme::px(66.0f),
        badge_min.y + HubTheme::px(66.0f)};
    ImGui::GetWindowDrawList()->AddRectFilled(
        badge_min, badge_max, IM_COL32(10, 72, 142, 255),
        HubTheme::px(10.0f));
    ImGui::GetWindowDrawList()->AddText(
        {badge_min.x + HubTheme::px(15.0f),
         badge_min.y + HubTheme::px(23.0f)},
        IM_COL32(116, 195, 255, 255), frame.hub_version.c_str());
    ImGui::Dummy({HubTheme::px(78.0f), HubTheme::px(68.0f)});
    ImGui::SameLine();
    ImGui::BeginGroup();
    const std::string editor_title =
        "Nexus Editor " + frame.hub_version;
    ImGui::TextUnformatted(editor_title.c_str());
    ImGui::SameLine();
    ImGui::TextColored(editor_available
            ? ImVec4{0.25f, 0.85f, 0.42f, 1.0f}
            : ImVec4{0.98f, 0.65f, 0.12f, 1.0f},
        editor_available ? hub_text(HubTextId::Installed)
                         : hub_text(HubTextId::Missing));
    const std::string editor_path =
        core::path_to_utf8(frame.editor_executable);
    ImGui::TextDisabled("%s", editor_path.c_str());
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", editor_path.c_str());
    if (editor_available && !file_error) {
        ImGui::TextDisabled(hub_text(HubTextId::WindowsX64ValueMBCurrent),
            static_cast<double>(editor_size) / (1024.0 * 1024.0));
    } else {
        ImGui::TextDisabled("%s", hub_text(HubTextId::CheckTheEditorPathInHubRuntimeContext));
    }
    ImGui::EndGroup();
    ImGui::EndChild();
    ImGui::PopStyleColor(2);

    ImGui::Dummy({0.0f, HubTheme::px(14.0f)});
    ImGui::PushStyleColor(ImGuiCol_ChildBg, HubTheme::dark()
        ? ImVec4{0.025f, 0.052f, 0.085f, 1.0f}
        : ImVec4{0.94f, 0.96f, 0.98f, 1.0f});
    ImGui::BeginChild("##InstallBoundary", {0.0f, HubTheme::px(88.0f)},
        ImGuiChildFlags_Borders,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::TextUnformatted(hub_text(HubTextId::VersionManagement));
    ImGui::TextDisabled("%s", hub_text(HubTextId::NexusHubCurrentlyUsesTheBundledLocal));
    ImGui::TextDisabled("%s", hub_text(HubTextId::EngineVersionCompatibilityIsStillCheckedBeforeLaunchIncompatible));
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::EndChild();
}

void draw_hub_installs(const HubUiFrame& frame, HubUiActions& actions) {
    ImGui::BeginChild("##RegistryInstallsPage", {0.0f, 0.0f}, false);
    ImGui::TextUnformatted(hub_text(HubTextId::Installs));
    ImGui::TextDisabled("%s", hub_text(HubTextId::ManageRegisteredNexusEditorInstallations));
    if (ImGui::Button(hub_text(HubTextId::LocateEditor),
            {HubTheme::px(142.0f), HubTheme::px(34.0f)}))
        actions.locate_editor_requested = true;
    ImGui::SameLine();
    if (ImGui::Button(hub_text(HubTextId::InstallLocalZIP),
            {HubTheme::px(150.0f), HubTheme::px(34.0f)}))
        actions.install_editor_package_requested = true;
    ImGui::SeparatorText(hub_text(HubTextId::InstalledVersions));

    const auto* installations = frame.editor_installations;
    if (!installations || installations->empty()) {
        ImGui::Dummy({0.0f, HubTheme::px(24.0f)});
        ImGui::TextUnformatted(hub_text(HubTextId::NoEditorInstallationsFound));
        ImGui::TextDisabled("%s", hub_text(HubTextId::InstallOrLocateNexusEditorBeforeOpening));
        ImGui::EndChild();
        return;
    }

    ImGui::Dummy({0.0f, HubTheme::px(8.0f)});
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(installations->size()), HubTheme::px(156.0f));
    while (clipper.Step()) {
        for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index) {
            const auto& editor = (*installations)[index];
            const bool valid = editor.validation_state ==
                EditorInstallationValidationState::Valid;
            ImGui::PushID(editor.editor_id.c_str());
            ImGui::PushStyleColor(ImGuiCol_Border, valid
                ? ImVec4{0.18f, 0.32f, 0.44f, 1.0f}
                        : ImVec4{0.62f, 0.28f, 0.16f, 1.0f});
            const float card_margin = HubTheme::px(12.0f);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + card_margin);
            ImGui::BeginChild("##EditorCard",
                {ImGui::GetContentRegionAvail().x - card_margin,
                 HubTheme::px(140.0f)},
                ImGuiChildFlags_Borders,
                ImGuiWindowFlags_NoScrollbar |
                    ImGuiWindowFlags_NoScrollWithMouse);
            const std::string title = "Nexus Editor " + editor.version;
            if (ImGui::Selectable(title.c_str(),
                    editor.editor_id == frame.selected_editor_installation_id))
                actions.selected_editor_installation_id = editor.editor_id;
            ImGui::SameLine();
            ImGui::TextColored(valid ? ImVec4{0.25f, 0.85f, 0.42f, 1.0f}
                                     : ImVec4{0.98f, 0.55f, 0.18f, 1.0f},
                "%s", valid ? hub_text(HubTextId::Valid)
                             : hub_text(HubTextId::MissingOrDamaged));
            if (editor.development_candidate) {
                ImGui::SameLine();
                ImGui::TextColored({0.35f, 0.70f, 1.0f, 1.0f},
                    "Development / %s", editor.build_type.c_str());
            }
            if (editor.managed_installation) {
                if (ImGui::Button(hub_text(HubTextId::Uninstall)))
                    actions.uninstall_editor_installation_id = editor.editor_id;
                ImGui::SameLine();
            }
            const auto path = core::path_to_utf8(editor.installation_root);
            ImGui::TextDisabled("%s", path.c_str());
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", path.c_str());
            ImGui::TextDisabled("%s / %s    %.1f MB", editor.platform.c_str(),
                editor.architecture.c_str(),
                static_cast<double>(editor.installed_bytes) / (1024.0 * 1024.0));
            if (!editor.error_message.empty())
                ImGui::TextColored({0.98f, 0.55f, 0.18f, 1.0f}, "%s",
                    editor.error_message.c_str());
            if (ImGui::Button(hub_text(HubTextId::ShowInExplorer)))
                actions.show_editor_installation_id = editor.editor_id;
            ImGui::SameLine();
            if (ImGui::Button(hub_text(HubTextId::CopyPath)))
                actions.copy_editor_installation_path_id = editor.editor_id;
            ImGui::SameLine();
            if (editor.development_candidate) {
                if (ImGui::Button(hub_text(HubTextId::RegisterDevelopment)))
                    actions.register_development_editor_installation_id =
                        editor.editor_id;
                ImGui::SameLine();
            }
            if (ImGui::Button(hub_text(HubTextId::RemoveFromList)))
                actions.remove_editor_installation_id = editor.editor_id;
            ImGui::EndChild();
            ImGui::PopStyleColor();
            ImGui::PopID();
            ImGui::Dummy({0.0f, HubTheme::px(16.0f)});
        }
    }
    if (frame.editor_version_conflict.visible) {
        ImGui::OpenPopup("Editor Version Conflict");
        if (ImGui::BeginPopupModal("Editor Version Conflict", nullptr,
                ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted(hub_text(HubTextId::AnEditorWithThisVersionAlreadyExists));
            ImGui::Text("%s: %s", hub_text(HubTextId::Version),
                frame.editor_version_conflict.version.c_str());
            ImGui::TextWrapped("%s", core::path_to_utf8(
                frame.editor_version_conflict.existing_path).c_str());
            ImGui::TextWrapped("%s", core::path_to_utf8(
                frame.editor_version_conflict.candidate_path).c_str());
            if (ImGui::Button(hub_text(HubTextId::ReplaceRecord)))
                actions.replace_editor_version_requested = true;
            ImGui::SameLine();
            if (ImGui::Button(hub_text(HubTextId::KeepBoth)))
                actions.keep_both_editor_versions_requested = true;
            ImGui::SameLine();
            if (ImGui::Button(hub_text(HubTextId::Cancel)))
                actions.cancel_editor_version_conflict_requested = true;
            ImGui::EndPopup();
        }
    }
    ImGui::EndChild();
}

void draw_settings_row(
    const char* id, const char* title, const char* description,
    const std::function<void()>& draw_control) {
    ImGui::PushID(id);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, HubTheme::dark()
        ? ImVec4{0.035f, 0.068f, 0.11f, 1.0f}
        : ImVec4{0.95f, 0.965f, 0.985f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_Border,
        ImVec4{0.11f, 0.19f, 0.28f, 1.0f});
    ImGui::BeginChild("##SettingsRow", {0.0f, HubTheme::px(84.0f)},
        ImGuiChildFlags_Borders,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::SetCursorPosY(HubTheme::px(17.0f));
    ImGui::TextUnformatted(title);
    ImGui::TextDisabled("%s", description);
    ImGui::SetCursorPos({
        ImGui::GetContentRegionMax().x - HubTheme::px(186.0f),
        HubTheme::px(24.0f)});
    draw_control();
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
    ImGui::PopID();
}

void draw_hub_settings(const HubUiFrame& frame, HubUiActions& actions) {
    ImGui::BeginChild("##SettingsPage", {0.0f, 0.0f}, false);
    ImGui::TextUnformatted(hub_text(HubTextId::Settings));
    ImGui::TextDisabled("%s", hub_text(HubTextId::HubPreferencesUpdatesAndProjectIndependentInformation));
    ImGui::Dummy({0.0f, HubTheme::px(14.0f)});

    draw_settings_row("Language", hub_text(HubTextId::Language),
        hub_text(HubTextId::ChooseTheNexusHubInterfaceLanguage), [&] {
            ImGui::SetNextItemWidth(HubTheme::px(172.0f));
            const char* current = frame.language == "en" ? "English" : "简体中文";
            if (ImGui::BeginCombo("##Language", current)) {
                if (ImGui::Selectable("简体中文", frame.language == "zh"))
                    actions.language = "zh";
                if (ImGui::Selectable("English", frame.language == "en"))
                    actions.language = "en";
                ImGui::EndCombo();
            }
        });
    ImGui::Dummy({0.0f, HubTheme::px(6.0f)});

    draw_settings_row("Appearance", hub_text(HubTextId::Appearance),
        hub_text(HubTextId::SwitchBetweenDarkAndLightHubThemes), [&] {
            bool dark_theme = frame.dark_theme;
            if (ImGui::Checkbox(hub_text(HubTextId::Dark), &dark_theme))
                actions.dark_theme = dark_theme;
        });
    ImGui::Dummy({0.0f, HubTheme::px(6.0f)});

    draw_settings_row("EditorsRoot", "EditorsRoot",
        hub_text(HubTextId::ManagedEditorInstallationDirectoryReadOnly), [&] {
            const auto path = core::path_to_utf8(frame.editors_root);
            ImGui::TextDisabled("%s", path.c_str());
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", path.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton(hub_text(HubTextId::Open))) actions.open_editors_root_requested = true;
        });
    ImGui::Dummy({0.0f, HubTheme::px(6.0f)});
    draw_settings_row("AutoScan", hub_text(HubTextId::AutomaticScan),
        hub_text(HubTextId::ScanManagedEditorsRootWhenHubStarts), [&] {
            bool enabled = frame.automatic_editor_scan;
            if (ImGui::Checkbox(hub_text(HubTextId::Enabled), &enabled))
                actions.automatic_editor_scan = enabled;
            ImGui::SameLine();
            if (ImGui::Button(hub_text(HubTextId::Rescan),
                    {HubTheme::px(112.0f), HubTheme::px(30.0f)}))
                actions.rescan_editors_requested = true;
        });
    ImGui::Dummy({0.0f, HubTheme::px(6.0f)});
    draw_settings_row("Registry", hub_text(HubTextId::InstallationRegistry),
        hub_text(HubTextId::PersistentEditorInstallationRecords), [&] {
            const auto path = core::path_to_utf8(frame.editor_registry_file);
            ImGui::TextDisabled("%s", path.c_str());
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", path.c_str());
        });
    ImGui::Dummy({0.0f, HubTheme::px(6.0f)});
    if (frame.development_editor_available) {
        draw_settings_row("DevelopmentEditor", hub_text(HubTextId::DevelopmentEditor),
            hub_text(HubTextId::ATemporaryDevelopmentEditorCandidateIsActive), [] {
                ImGui::TextColored({0.35f, 0.75f, 1.0f, 1.0f}, "%s",
                    hub_text(HubTextId::DevelopmentMode));
            });
        ImGui::Dummy({0.0f, HubTheme::px(6.0f)});
    }

    draw_settings_row("Update", hub_text(HubTextId::HubUpdate),
        hub_text(HubTextId::ThisVersionShipsWithNexusOnlineUpdates), [] {
            ImGui::BeginDisabled();
            ImGui::Button(hub_text(HubTextId::CheckForUpdates),
                {HubTheme::px(172.0f), HubTheme::px(34.0f)});
            ImGui::EndDisabled();
        });
    ImGui::Dummy({0.0f, HubTheme::px(6.0f)});

    const float about_height = std::max(
        HubTheme::px(126.0f), ImGui::GetContentRegionAvail().y);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, HubTheme::dark()
        ? ImVec4{0.025f, 0.052f, 0.085f, 1.0f}
        : ImVec4{0.94f, 0.96f, 0.98f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_Border,
        ImVec4{0.11f, 0.19f, 0.28f, 1.0f});
    ImGui::BeginChild("##About", {0.0f, about_height},
        ImGuiChildFlags_Borders,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::TextUnformatted(hub_text(HubTextId::AboutNexusHub));
    ImGui::Dummy({0.0f, HubTheme::px(4.0f)});
    ImGui::TextDisabled("%s", hub_text(HubTextId::LocalProjectManagementAndEditorLauncherFor));
    ImGui::TextDisabled(hub_text(HubTextId::HubVersionValue), frame.hub_version.c_str());
    const std::string editor_path = core::path_to_utf8(frame.editor_executable);
    ImGui::TextDisabled(hub_text(HubTextId::CurrentEditorValue), editor_path.c_str());
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", editor_path.c_str());
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
    ImGui::EndChild();
}

#ifdef _WIN32
void enable_light_window_chrome(GLFWwindow* window) {
    if (window == nullptr) return;
    const HWND handle = glfwGetWin32Window(window);
    if (handle == nullptr) return;

    using DwmSetWindowAttributeFn = HRESULT(WINAPI*)(
        HWND, DWORD, LPCVOID, DWORD);
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (dwm == nullptr) return;
    const auto set_attribute = reinterpret_cast<DwmSetWindowAttributeFn>(
        GetProcAddress(dwm, "DwmSetWindowAttribute"));
    if (set_attribute != nullptr) {
        const BOOL enabled = FALSE;
        // 20 is DWMWA_USE_IMMERSIVE_DARK_MODE on current Windows 10/11;
        // older Windows 10 builds expose the same behavior as attribute 19.
        constexpr DWORD dark_mode = 20;
        constexpr DWORD legacy_dark_mode = 19;
        if (FAILED(set_attribute(
                handle, dark_mode, &enabled, sizeof(enabled)))) {
            set_attribute(
                handle, legacy_dark_mode, &enabled, sizeof(enabled));
        }
    }
    FreeLibrary(dwm);
}
#endif

} // namespace

class GlfwHubPlatform::Impl {
public:
    struct CachedFrame {
        HubUiFrame frame;
        std::vector<HubProjectViewModel> projects;
        std::vector<HubUiNotice> notices;
        std::vector<HubPresentedError> errors;
        std::vector<HubTaskViewModel> tasks;
        std::vector<ProjectTemplateInfo> templates;

        void assign(const HubUiFrame& source) {
            frame = source;
            projects = source.projects ? *source.projects
                                       : std::vector<HubProjectViewModel>{};
            notices = source.notices ? *source.notices
                                     : std::vector<HubUiNotice>{};
            errors = source.errors ? *source.errors
                                   : std::vector<HubPresentedError>{};
            tasks = source.tasks ? *source.tasks
                                 : std::vector<HubTaskViewModel>{};
            templates = source.project_templates
                ? *source.project_templates
                : std::vector<ProjectTemplateInfo>{};
            frame.projects = &projects;
            frame.notices = &notices;
            frame.errors = &errors;
            frame.tasks = &tasks;
            frame.project_templates = &templates;
        }
    };

    GlfwWindow window;
    CachedFrame cached_frame;
    bool has_cached_frame = false;
    bool rendering_resize_frame = false;
};

bool GlfwHubPlatform::create_window(
    uint32_t width, uint32_t height, std::string* error) {
    try {
        if (impl_ == nullptr) impl_ = new Impl();
        WindowDesc description;
        description.title = "Nexus Hub";
        description.width = width;
        description.height = height;
        description.require_vulkan = false;
        description.use_opengl = true;
        impl_->window.create(description);
        glfwSetWindowSizeLimits(impl_->window.native_handle(),
            960, 640, GLFW_DONT_CARE, GLFW_DONT_CARE);
        impl_->window.set_user_data(this);
        impl_->window.set_resize_callback(
            GlfwHubPlatform::framebuffer_resize_callback);
        impl_->window.set_refresh_callback(
            GlfwHubPlatform::window_refresh_callback);
#ifdef _WIN32
        enable_light_window_chrome(impl_->window.native_handle());
#endif
        glfwMakeContextCurrent(impl_->window.native_handle());
        glfwSwapInterval(1);
        return true;
    } catch (const std::exception& exception) {
        if (error) *error = exception.what();
        return false;
    }
}

bool GlfwHubPlatform::initialize_ui(
    const HubUiInitialization& initialization,
    std::string* error) {
    if (impl_ == nullptr || impl_->window.native_handle() == nullptr) {
        if (error) *error = "Hub window is not available";
        return false;
    }
    if (glfwGetCurrentContext() != impl_->window.native_handle()) {
        if (error) *error = "Hub OpenGL context is not current";
        return false;
    }
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    float x_scale = 1.0f;
    float y_scale = 1.0f;
    glfwGetWindowContentScale(
        impl_->window.native_handle(), &x_scale, &y_scale);
    dpi_scale_ = std::max(x_scale, y_scale);
    HubTheme::apply(dpi_scale_, initialization.dark_theme);
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    const std::string font_path = core::path_to_utf8(initialization.font_file);
    if (!font_path.empty() &&
        std::filesystem::is_regular_file(initialization.font_file)) {
        io.Fonts->AddFontFromFileTTF(
            font_path.c_str(), HubTheme::px(15.5f));
    }
    std::filesystem::path chinese_font =
        initialization.font_file.parent_path() / "NotoSansSC-Regular.otf";
#ifdef _WIN32
    if (!std::filesystem::is_regular_file(chinese_font))
        chinese_font = L"C:\\Windows\\Fonts\\msyh.ttc";
#endif
    if (std::filesystem::is_regular_file(chinese_font)) {
        ImFontConfig merge{};
        merge.MergeMode = true;
        merge.OversampleH = 2;
        merge.OversampleV = 2;
        const std::string chinese_path = core::path_to_utf8(chinese_font);
        io.Fonts->AddFontFromFileTTF(
            chinese_path.c_str(), HubTheme::px(15.5f), &merge,
            io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
    }
    if (!ImGui_ImplGlfw_InitForOpenGL(impl_->window.native_handle(), true)) {
        ImGui::DestroyContext();
        if (error) *error = "Cannot initialize ImGui GLFW backend";
        return false;
    }
    if (!ImGui_ImplOpenGL3_Init("#version 330")) {
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        if (error) *error = "Cannot initialize ImGui OpenGL backend";
        return false;
    }
    ui_initialized_ = true;
    return true;
}

bool GlfwHubPlatform::should_close() const {
    return impl_ == nullptr || impl_->window.should_close();
}

void GlfwHubPlatform::process_events() {
    if (impl_ != nullptr) impl_->window.poll_events();
}

HubUiActions GlfwHubPlatform::render_ui(const HubUiFrame& frame) {
    HubUiActions actions;
    if (!ui_initialized_) return actions;
    if (impl_ != nullptr && !impl_->rendering_resize_frame) {
        impl_->cached_frame.assign(frame);
        impl_->has_cached_frame = true;
    }
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    g_hub_language = frame.language == "en" ? HubLanguage::EnUS : HubLanguage::ZhCN;
    if (HubTheme::dark() != frame.dark_theme)
        HubTheme::apply(dpi_scale_, frame.dark_theme);

    if (!ImGui::IsAnyItemActive() &&
        frame.search_query != search_buffer_) {
        std::strncpy(search_buffer_, frame.search_query.c_str(),
            sizeof(search_buffer_) - 1);
        search_buffer_[sizeof(search_buffer_) - 1] = '\0';
    }

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(viewport->WorkSize, ImGuiCond_Always);
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::Begin("##HubRoot", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBringToFrontOnFocus);

    if (frame.create_project.visible) {
        if (!ImGui::IsPopupOpen("创建项目")) {
            std::strncpy(project_name_buffer_,
                frame.create_project.project_name.c_str(),
                sizeof(project_name_buffer_) - 1);
            project_name_buffer_[sizeof(project_name_buffer_) - 1] = '\0';
            ImGui::OpenPopup("创建项目");
        }
    }
    if (ImGui::IsPopupOpen("创建项目"))
        ImGui::SetNextWindowSize(
            {HubTheme::px(590.0f), HubTheme::px(390.0f)},
            ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("创建项目", nullptr,
            ImGuiWindowFlags_NoResize)) {
        ImGui::BeginDisabled(frame.create_project.task_running);
        ImGui::TextUnformatted("项目模板");
        ImGui::SetNextItemWidth(-1.0f);
        const ProjectTemplateInfo* selected_template = frame.project_templates
            ? ProjectTemplateCatalog::find(*frame.project_templates,
                frame.create_project.template_name)
            : nullptr;
        const std::string template_label = selected_template
            ? localized_template_name(*selected_template)
            : frame.create_project.template_name;
        if (ImGui::BeginCombo("##ProjectTemplate", template_label.c_str())) {
            if (frame.project_templates != nullptr) {
                for (const auto& project_template : *frame.project_templates) {
                    const bool selected = project_template.template_id ==
                        frame.create_project.template_name;
                    ImGui::BeginDisabled(!project_template.available);
                    const std::string label =
                        localized_template_name(project_template);
                    if (ImGui::Selectable(label.c_str(), selected))
                        actions.create_project_template =
                            project_template.template_id;
                    ImGui::EndDisabled();
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                        ImGui::SetTooltip("%s", project_template.available
                            ? project_template.description.c_str()
                            : project_template.error_message.c_str());
                    if (selected) ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        if (selected_template != nullptr) {
            ImGui::TextWrapped("%s", selected_template->available
                ? selected_template->description.c_str()
                : selected_template->error_message.c_str());
        }
        ImGui::TextUnformatted(hub_text(HubTextId::EditorVersion));
        const auto selected_editor = std::find_if(
            frame.create_project.available_editors.begin(),
            frame.create_project.available_editors.end(), [&](const auto& editor) {
                return editor.editor_id == frame.create_project.editor_installation_id;
            });
        const std::string editor_label = selected_editor ==
                frame.create_project.available_editors.end()
            ? std::string(hub_text(HubTextId::NoAvailableEditor))
            : selected_editor->version + " / " + selected_editor->platform +
                " / " + selected_editor->architecture;
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::BeginCombo("##CreateProjectEditor", editor_label.c_str())) {
            for (const auto& editor : frame.create_project.available_editors) {
                const std::string label = editor.version + " / " +
                    editor.platform + " / " + editor.architecture;
                const bool selected = editor.editor_id ==
                    frame.create_project.editor_installation_id;
                if (ImGui::Selectable(label.c_str(), selected))
                    actions.create_project_editor_installation_id = editor.editor_id;
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        if (frame.create_project.available_editors.empty())
            ImGui::TextColored({0.98f, 0.55f, 0.18f, 1.0f}, "%s",
                hub_text(HubTextId::ImportAValidEditorOnTheInstalls));
        ImGui::Dummy({0.0f, HubTheme::px(8.0f)});
        ImGui::TextUnformatted("项目名称");
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::InputTextWithHint("##CreateProjectName",
                "我的 Nexus 项目", project_name_buffer_,
                sizeof(project_name_buffer_)))
            actions.create_project_name = std::string(project_name_buffer_);

        ImGui::Dummy({0.0f, HubTheme::px(8.0f)});
        ImGui::TextUnformatted("保存位置");
        const float browse_width = HubTheme::px(92.0f);
        const std::string parent =
            core::path_to_utf8(frame.create_project.parent_directory);
        ImGui::BeginChild("##CreateProjectParent",
            {ImGui::GetContentRegionAvail().x - browse_width -
                 ImGui::GetStyle().ItemSpacing.x,
             ImGui::GetFrameHeight()}, true,
            ImGuiWindowFlags_NoScrollbar);
        ImGui::TextUnformatted(parent.c_str());
        ImGui::EndChild();
        ImGui::SameLine();
        if (ImGui::Button("浏览...", {browse_width, 0.0f}))
            actions.browse_project_parent_requested = true;
        ImGui::EndDisabled();

        ImGui::Dummy({0.0f, HubTheme::px(8.0f)});
        ImGui::TextDisabled("项目根目录");
        ImGui::TextWrapped("%s",
            core::path_to_utf8(frame.create_project.project_root).c_str());
        ImGui::TextDisabled("项目文件");
        ImGui::TextWrapped("%s",
            core::path_to_utf8(frame.create_project.project_file).c_str());
        const ImVec4 state_color = frame.create_project.can_create ||
            frame.create_project.task_running
            ? ImVec4{0.42f, 0.78f, 0.50f, 1.0f}
            : ImVec4{0.95f, 0.50f, 0.42f, 1.0f};
        ImGui::TextColored(state_color, "%s",
            frame.create_project.task_running
                ? frame.create_project.task_state.c_str()
                : frame.create_project.validation_message.c_str());
        if (frame.create_project.task_running)
            ImGui::ProgressBar(frame.create_project.task_progress,
                {-1.0f, HubTheme::px(18.0f)});

        bool launch_editor = frame.create_project.launch_editor_after_create;
        ImGui::BeginDisabled(frame.create_project.task_running);
        if (ImGui::Checkbox("创建后在 Nexus Editor 中打开", &launch_editor))
            actions.launch_editor_after_create = launch_editor;
        ImGui::EndDisabled();

        ImGui::SetCursorPosY(ImGui::GetWindowHeight() - HubTheme::px(50.0f));
        const float buttons_width = HubTheme::px(212.0f);
        ImGui::SetCursorPosX(ImGui::GetContentRegionMax().x - buttons_width);
        ImGui::BeginDisabled(frame.create_project.task_running);
        if (ImGui::Button("取消", {HubTheme::px(96.0f), HubTheme::px(32.0f)})) {
            actions.close_create_project_requested = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!frame.create_project.can_create ||
            frame.create_project.task_running);
        if (ImGui::Button("创建", {HubTheme::px(104.0f), HubTheme::px(32.0f)})) {
            actions.create_project_requested = true;
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }

    if (frame.locate_mismatch.visible &&
        !ImGui::IsPopupOpen("发现不同的项目"))
        ImGui::OpenPopup("发现不同的项目");
    if (ImGui::IsPopupOpen("发现不同的项目"))
        ImGui::SetNextWindowSize(
            {HubTheme::px(560.0f), HubTheme::px(300.0f)},
            ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("发现不同的项目", nullptr,
            ImGuiWindowFlags_NoResize)) {
        ImGui::TextWrapped(
            "所选 .nproject 属于另一个项目，原有的失效项目记录不会被修改。");
        ImGui::Separator();
        ImGui::TextDisabled("原项目");
        ImGui::Text("%s", frame.locate_mismatch.original_project_name.c_str());
        ImGui::TextWrapped("UUID: %s",
            frame.locate_mismatch.original_project_uuid.c_str());
        ImGui::Dummy({0.0f, HubTheme::px(6.0f)});
        ImGui::TextDisabled("所选项目");
        ImGui::Text("%s", frame.locate_mismatch.candidate_project_name.c_str());
        ImGui::TextWrapped("UUID: %s",
            frame.locate_mismatch.candidate_project_uuid.c_str());
        ImGui::TextWrapped("%s", core::path_to_utf8(
            frame.locate_mismatch.candidate_project_file).c_str());
        ImGui::SetCursorPosY(ImGui::GetWindowHeight() - HubTheme::px(50.0f));
        ImGui::SetCursorPosX(ImGui::GetContentRegionMax().x -
            HubTheme::px(244.0f));
        if (ImGui::Button("取消",
                {HubTheme::px(96.0f), HubTheme::px(32.0f)})) {
            actions.cancel_locate_mismatch_requested = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("添加为新项目",
                {HubTheme::px(136.0f), HubTheme::px(32.0f)})) {
            actions.add_located_as_new_requested = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (frame.editor_already_running.visible &&
        !ImGui::IsPopupOpen("项目已打开"))
        ImGui::OpenPopup("项目已打开");
    if (ImGui::IsPopupOpen("项目已打开"))
        ImGui::SetNextWindowSize(
            {HubTheme::px(500.0f), HubTheme::px(220.0f)},
            ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("项目已打开", nullptr,
            ImGuiWindowFlags_NoResize)) {
        ImGui::TextWrapped("“%s”已经在 NexusEditor 中打开。",
            frame.editor_already_running.project_name.c_str());
        ImGui::TextDisabled("进程 ID：%llu",
            static_cast<unsigned long long>(
                frame.editor_already_running.process_id));
        ImGui::TextWrapped(
            "切换到现有编辑器，还是启动一个新实例？");
        ImGui::SetCursorPosY(ImGui::GetWindowHeight() - HubTheme::px(50.0f));
        ImGui::SetCursorPosX(ImGui::GetContentRegionMax().x -
            HubTheme::px(350.0f));
        if (ImGui::Button("取消",
                {HubTheme::px(88.0f), HubTheme::px(32.0f)})) {
            actions.cancel_editor_launch_requested = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("启动新实例",
                {HubTheme::px(112.0f), HubTheme::px(32.0f)})) {
            actions.launch_new_editor_requested = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("切换到现有实例",
                {HubTheme::px(128.0f), HubTheme::px(32.0f)})) {
            actions.focus_existing_editor_requested = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (frame.engine_version_warning.visible &&
        !ImGui::IsPopupOpen("引擎版本警告"))
        ImGui::OpenPopup("引擎版本警告");
    if (ImGui::IsPopupOpen("引擎版本警告"))
        ImGui::SetNextWindowSize(
            {HubTheme::px(520.0f), HubTheme::px(250.0f)},
            ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("引擎版本警告", nullptr,
            ImGuiWindowFlags_NoResize)) {
        ImGui::TextWrapped("“%s”由另一个兼容的引擎版本创建。",
            frame.engine_version_warning.project_name.c_str());
        ImGui::Separator();
        ImGui::Text("项目版本：%s",
            frame.engine_version_warning.project_version.c_str());
        ImGui::Text("本地编辑器版本：%s",
            frame.engine_version_warning.editor_version.c_str());
        ImGui::TextWrapped("%s",
            frame.engine_version_warning.reason.c_str());
        ImGui::SetCursorPosY(ImGui::GetWindowHeight() - HubTheme::px(50.0f));
        ImGui::SetCursorPosX(ImGui::GetContentRegionMax().x -
            HubTheme::px(220.0f));
        if (ImGui::Button("取消",
                {HubTheme::px(88.0f), HubTheme::px(32.0f)})) {
            actions.cancel_version_warning_requested = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("仍然打开",
                {HubTheme::px(120.0f), HubTheme::px(32.0f)})) {
            actions.confirm_version_warning_requested = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (frame.missing_editor.visible &&
        !ImGui::IsPopupOpen("缺少项目所需 Editor"))
        ImGui::OpenPopup("缺少项目所需 Editor");
    if (ImGui::BeginPopupModal("缺少项目所需 Editor", nullptr,
            ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("%s: %s", hub_text(HubTextId::Project),
            frame.missing_editor.project_name.c_str());
        ImGui::Text("%s: %s", hub_text(HubTextId::RequiredVersion),
            frame.missing_editor.required_version.empty()
                ? hub_text(HubTextId::NotDeclared)
                : frame.missing_editor.required_version.c_str());
        ImGui::SeparatorText(hub_text(HubTextId::InstalledVersions2));
        if (frame.missing_editor.installed_versions.empty())
            ImGui::TextDisabled("%s", hub_text(HubTextId::None));
        else for (const auto& version : frame.missing_editor.installed_versions)
            ImGui::BulletText("%s", version.c_str());
        ImGui::TextWrapped("%s", frame.missing_editor.reason.c_str());
        if (ImGui::Button(hub_text(HubTextId::GoToInstalls))) {
            actions.missing_editor_go_to_installs_requested = true;
            current_page_ = Page::Installs;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(hub_text(HubTextId::LocateEditor))) {
            actions.missing_editor_locate_requested = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(hub_text(HubTextId::Cancel))) {
            actions.missing_editor_cancel_requested = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    const float content_height = ImGui::GetContentRegionAvail().y -
        HubTheme::status_bar_height();
    ImGui::BeginChild(
        "##HubSidebar",
        {HubTheme::sidebar_width(), 0.0f},
        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::TextUnformatted("NEXUS");
    ImGui::SameLine();
    ImGui::TextColored({0.12f, 0.55f, 1.0f, 1.0f}, "HUB");
    ImGui::Dummy({0.0f, HubTheme::px(18.0f)});
    ImGui::PushStyleColor(ImGuiCol_Button,
        current_page_ == Page::Home
            ? ImGui::GetStyleColorVec4(ImGuiCol_Header)
            : ImGui::GetStyleColorVec4(ImGuiCol_Button));
    if (ImGui::Button(hub_text(HubTextId::Home), {-1.0f, HubTheme::px(42.0f)}))
        current_page_ = Page::Home;
    ImGui::PopStyleColor();
    ImGui::PushStyleColor(ImGuiCol_Button,
        current_page_ == Page::Projects
            ? ImGui::GetStyleColorVec4(ImGuiCol_Header)
            : ImGui::GetStyleColorVec4(ImGuiCol_Button));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
        ImGui::GetStyleColorVec4(ImGuiCol_HeaderHovered));
    if (ImGui::Button(hub_text(HubTextId::Projects), {-1.0f, HubTheme::px(42.0f)}))
        current_page_ = Page::Projects;
    ImGui::PopStyleColor(2);
    ImGui::PushStyleColor(ImGuiCol_Button,
        current_page_ == Page::Installs
            ? ImGui::GetStyleColorVec4(ImGuiCol_Header)
            : ImGui::GetStyleColorVec4(ImGuiCol_Button));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
        ImGui::GetStyleColorVec4(ImGuiCol_HeaderHovered));
    if (ImGui::Button(hub_text(HubTextId::Installs2), {-1.0f, HubTheme::px(42.0f)}))
        current_page_ = Page::Installs;
    ImGui::PopStyleColor(2);
    ImGui::PushStyleColor(ImGuiCol_Button,
        current_page_ == Page::Settings
            ? ImGui::GetStyleColorVec4(ImGuiCol_Header)
            : ImGui::GetStyleColorVec4(ImGuiCol_Button));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
        ImGui::GetStyleColorVec4(ImGuiCol_HeaderHovered));
    if (ImGui::Button(hub_text(HubTextId::Settings2), {-1.0f, HubTheme::px(42.0f)}))
        current_page_ = Page::Settings;
    ImGui::PopStyleColor(2);
    ImGui::Button(hub_text(HubTextId::Community),
        {-1.0f, HubTheme::px(42.0f)});
    ImGui::EndChild();

    ImGui::SameLine(0.0f, HubTheme::px(12.0f));
    ImGui::BeginChild("##HubMain", {0.0f, content_height}, false);
    if (current_page_ == Page::Home) {
        bool open_projects = false;
        draw_hub_home(frame, open_projects);
        if (open_projects) current_page_ = Page::Projects;
    } else if (current_page_ == Page::Installs) {
        draw_hub_installs(frame, actions);
    } else if (current_page_ == Page::Settings) {
        draw_hub_settings(frame, actions);
    } else {
        ImGui::BeginChild("##HubToolbar",
        {0.0f, HubTheme::toolbar_height()}, false);
    const float action_button_width = HubTheme::primary_button_size().x;
    const float search_width = action_button_width * 1.5f;
    const float toolbar_group_width = search_width +
        action_button_width * 2.0f +
        ImGui::GetStyle().ItemSpacing.x * 2.0f;
    ImGui::SetCursorPosX(std::max(
        ImGui::GetCursorPosX(),
        ImGui::GetContentRegionMax().x - toolbar_group_width));
    ImGui::SetNextItemWidth(search_width);
    if (ImGui::InputTextWithHint(
            "##ProjectSearch", hub_text(HubTextId::SearchProjectName),
            search_buffer_, sizeof(search_buffer_)))
        actions.search_query = std::string(search_buffer_);
    ImGui::SameLine();
    if (ImGui::Button(hub_text(HubTextId::OpenProject), HubTheme::primary_button_size()))
        actions.open_project_requested = true;
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.03f, 0.38f, 0.86f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{0.05f, 0.48f, 1.0f, 1.0f});
    if (ImGui::Button(hub_text(HubTextId::NewProject), HubTheme::primary_button_size()))
        actions.new_project_requested = true;
    ImGui::PopStyleColor(2);
        ImGui::EndChild();
    if (frame.notices != nullptr) {
        for (const auto& notice : *frame.notices) {
            const ImVec4 color = notice.severity == HubNoticeSeverity::Error
                ? ImVec4{0.55f, 0.16f, 0.18f, 1.0f}
                : notice.severity == HubNoticeSeverity::Warning
                    ? ImVec4{0.42f, 0.29f, 0.10f, 1.0f}
                    : ImVec4{0.10f, 0.28f, 0.46f, 1.0f};
            ImGui::PushStyleColor(ImGuiCol_ChildBg, color);
            ImGui::PushID(static_cast<int>(notice.notice_id));
            ImGui::BeginChild("##HubNotice", {0.0f, HubTheme::px(58.0f)}, true);
            ImGui::TextUnformatted(notice.title.c_str());
            ImGui::TextDisabled("%s", notice.message.c_str());
            ImGui::SameLine(ImGui::GetContentRegionMax().x - HubTheme::px(24.0f));
            if (ImGui::SmallButton("x"))
                actions.dismiss_notice_id = notice.notice_id;
            ImGui::EndChild();
            ImGui::PopID();
            ImGui::PopStyleColor();
        }
    }
    if (frame.errors != nullptr) {
        for (const auto& error : *frame.errors) {
            ImGui::PushStyleColor(ImGuiCol_ChildBg,
                ImVec4{0.55f, 0.16f, 0.18f, 1.0f});
            ImGui::PushID(static_cast<int>(error.error_id));
            ImGui::BeginChild("##HubError", {0.0f, HubTheme::px(82.0f)}, true);
            ImGui::TextUnformatted(error.title.c_str());
            if (error.repeat_count > 1)
                ImGui::TextDisabled("%s  x%u", error.message.c_str(),
                    error.repeat_count);
            else
                ImGui::TextDisabled("%s", error.message.c_str());
            if (ImGui::SmallButton("复制详情"))
                ImGui::SetClipboardText(error.details.c_str());
            ImGui::SameLine();
            ImGui::BeginDisabled(error.log_file.empty());
            if (ImGui::SmallButton("打开日志"))
                actions.open_error_log_id = error.error_id;
            ImGui::EndDisabled();
            ImGui::SameLine(ImGui::GetContentRegionMax().x - HubTheme::px(24.0f));
            if (ImGui::SmallButton("x"))
                actions.dismiss_error_id = error.error_id;
            ImGui::EndChild();
            ImGui::PopID();
            ImGui::PopStyleColor();
        }
    }

    const HubProjectViewModel* selected_project = nullptr;
    if (frame.projects != nullptr && !frame.selected_project_uuid.empty()) {
        const auto selected = std::find_if(
            frame.projects->begin(), frame.projects->end(),
            [&](const HubProjectViewModel& project) {
                return project.project_uuid == frame.selected_project_uuid;
            });
        if (selected != frame.projects->end()) selected_project = &*selected;
    }
    if (selected_project != nullptr &&
        (!selected_project->path_available ||
         selected_project->validation_state ==
            HubProjectValidationState::Invalid)) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg,
            selected_project->path_available
                ? ImVec4{0.55f, 0.16f, 0.18f, 1.0f}
                : ImVec4{0.42f, 0.29f, 0.10f, 1.0f});
        ImGui::BeginChild("##SelectedProjectState",
            {0.0f, HubTheme::px(58.0f)}, true);
        ImGui::TextUnformatted(selected_project->path_available
            ? "项目验证失败"
            : "项目路径不可用");
        ImGui::TextDisabled("%s",
            selected_project->error_message.empty()
                ? "请重新定位 .nproject 文件以恢复此记录。"
                : selected_project->error_message.c_str());
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    const size_t project_count = frame.projects == nullptr
        ? 0 : frame.projects->size();

    if (project_count == 0) {
        const float y = ImGui::GetContentRegionAvail().y * 0.35f;
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + y);
        const bool no_history = frame.total_project_count == 0;
        const char* empty_text = no_history
            ? hub_text(HubTextId::NoRecentProjects)
            : hub_text(HubTextId::NoProjectsMatchTheSearch);
        const float width = ImGui::CalcTextSize(empty_text).x;
        ImGui::SetCursorPosX(std::max(
            0.0f, (ImGui::GetContentRegionAvail().x - width) * 0.5f));
        ImGui::TextDisabled("%s", empty_text);
        ImGui::Dummy({0.0f, HubTheme::px(10.0f)});
        if (no_history) {
            const float buttons_width = HubTheme::px(246.0f);
            ImGui::SetCursorPosX(std::max(
                0.0f, (ImGui::GetContentRegionAvail().x - buttons_width) * 0.5f));
            if (ImGui::Button(hub_text(HubTextId::CreateProject), HubTheme::primary_button_size()))
                actions.new_project_requested = true;
            ImGui::SameLine();
            if (ImGui::Button(hub_text(HubTextId::OpenExistingProject), HubTheme::primary_button_size()))
                actions.open_project_requested = true;
        } else {
            const float button_width = HubTheme::px(118.0f);
            ImGui::SetCursorPosX(std::max(
                0.0f, (ImGui::GetContentRegionAvail().x - button_width) * 0.5f));
            if (ImGui::Button(hub_text(HubTextId::ClearSearch), {button_width, HubTheme::px(34.0f)}))
                actions.clear_search_requested = true;
        }
    } else {
        draw_project_card_grid(frame, actions);
    }
    if (false && ImGui::BeginTable("##RecentProjects", 5,
        ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
        ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY,
        {0.0f, ImGui::GetContentRegionAvail().y})) {
        ImGui::TableSetupColumn("项目", ImGuiTableColumnFlags_WidthStretch, 0.30f);
        ImGui::TableSetupColumn("路径", ImGuiTableColumnFlags_WidthStretch, 0.46f);
        ImGui::TableSetupColumn("修改时间", ImGuiTableColumnFlags_WidthFixed,
            HubTheme::px(135.0f));
        ImGui::TableSetupColumn("编辑器版本", ImGuiTableColumnFlags_WidthFixed,
            HubTheme::px(90.0f));
        ImGui::TableSetupColumn("状态", ImGuiTableColumnFlags_WidthFixed,
            HubTheme::px(105.0f));
        ImGui::TableHeadersRow();
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(project_count));
        while (clipper.Step()) {
            for (int index = clipper.DisplayStart;
                 index < clipper.DisplayEnd; ++index) {
                const auto& project = (*frame.projects)[index];
                ImGui::PushID(project.project_uuid.c_str());
                ImGui::TableNextRow(0, HubTheme::px(38.0f));
                ImGui::TableSetColumnIndex(0);
                const bool selected = project.project_uuid ==
                    frame.selected_project_uuid;
                if (ImGui::Selectable(project.project_name.c_str(), selected,
                        ImGuiSelectableFlags_SpanAllColumns |
                        ImGuiSelectableFlags_AllowOverlap,
                        {0.0f, HubTheme::px(30.0f)}))
                    actions.selected_project_uuid = project.project_uuid;
                if (ImGui::IsItemHovered() &&
                    ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) &&
                    project.path_available)
                    actions.open_project_uuid = project.project_uuid;
                if (ImGui::BeginPopupContextItem("ProjectCardActions")) {
                    ImGui::BeginDisabled(!project.path_available);
                    if (ImGui::MenuItem("打开"))
                        actions.open_project_uuid = project.project_uuid;
                    ImGui::EndDisabled();
                    if (ImGui::MenuItem("在资源管理器中显示"))
                        actions.show_in_explorer_uuid = project.project_uuid;
                    if (ImGui::MenuItem("复制路径"))
                        actions.copy_project_path_uuid = project.project_uuid;
                    if (!project.path_available &&
                        ImGui::MenuItem("重新定位项目..."))
                        actions.locate_project_uuid = project.project_uuid;
                    ImGui::Separator();
                    if (ImGui::MenuItem("从列表移除"))
                        actions.remove_from_list_uuid = project.project_uuid;
                    ImGui::EndPopup();
                }
                ImGui::TableSetColumnIndex(1);
                ImGui::TextDisabled("%s",
                    core::path_to_utf8(project.project_file).c_str());
                ImGui::TableSetColumnIndex(2);
                const std::string last_opened =
                    format_last_opened(project.last_opened_time);
                ImGui::TextDisabled("%s", last_opened.c_str());
                ImGui::TableSetColumnIndex(3);
                ImGui::TextUnformatted(project.engine_version.c_str());
                ImGui::TableSetColumnIndex(4);
                if (!project.path_available) {
                    ImGui::TextColored({0.95f, 0.55f, 0.28f, 1.0f}, "路径失效");
                } else {
                    const char* status = "等待验证";
                    if (project.validation_state == HubProjectValidationState::Validating)
                        status = "验证中";
                    else if (project.validation_state == HubProjectValidationState::Valid)
                        status = "可打开";
                    else if (project.validation_state == HubProjectValidationState::Invalid)
                        status = "无效";
                    ImGui::TextUnformatted(status);
                }
                if (!project.error_message.empty() && ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s", project.error_message.c_str());
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }
    }
    ImGui::EndChild();

    ImGui::PushStyleColor(
        ImGuiCol_ChildBg, ImVec4{0.025f, 0.050f, 0.085f, 1.0f});
    ImGui::PushStyleVar(
        ImGuiStyleVar_WindowPadding,
        ImVec2{HubTheme::px(10.0f), HubTheme::px(5.0f)});
    ImGui::BeginChild(
        "##HubStatus", {0.0f, 0.0f}, false,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::TextDisabled("Nexus Hub %s", frame.hub_version.c_str());
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::End();

    ImGui::Render();
    int width = 0;
    int height = 0;
    glfwGetFramebufferSize(impl_->window.native_handle(), &width, &height);
    glViewport(0, 0, width, height);
    glClearColor(0.08f, 0.08f, 0.08f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    glfwSwapBuffers(impl_->window.native_handle());
    return actions;
}

void GlfwHubPlatform::framebuffer_resize_callback(
    void* user_data, uint32_t width, uint32_t height) {
    if (width == 0 || height == 0) return;
    auto* platform = static_cast<GlfwHubPlatform*>(user_data);
    if (platform != nullptr) platform->render_cached_frame_during_resize();
}

void GlfwHubPlatform::window_refresh_callback(void* user_data) {
    auto* platform = static_cast<GlfwHubPlatform*>(user_data);
    if (platform != nullptr) platform->render_cached_frame_during_resize();
}

void GlfwHubPlatform::render_cached_frame_during_resize() {
    if (!ui_initialized_ || impl_ == nullptr ||
        !impl_->has_cached_frame || impl_->rendering_resize_frame)
        return;
    impl_->rendering_resize_frame = true;
    render_ui(impl_->cached_frame.frame);
    impl_->rendering_resize_frame = false;
}

void GlfwHubPlatform::framebuffer_size(
    uint32_t& width, uint32_t& height) const {
    if (impl_ == nullptr) {
        width = height = 0;
        return;
    }
    impl_->window.framebuffer_size(width, height);
}

void GlfwHubPlatform::shutdown_ui() {
    if (!ui_initialized_) return;
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    ui_initialized_ = false;
}

void GlfwHubPlatform::destroy_window() {
    if (impl_ != nullptr) {
        impl_->window.destroy();
        delete impl_;
        impl_ = nullptr;
    }
}

void GlfwHubPlatform::show_error(
    const std::string& title, const std::string& message) {
    std::cerr << title << ": " << message << '\n';
#ifdef _WIN32
    MessageBoxA(nullptr, message.c_str(), title.c_str(),
        MB_OK | MB_ICONERROR | MB_TASKMODAL);
#endif
}

HubShellResult GlfwHubPlatform::show_in_file_manager(
    const std::filesystem::path& path) {
    if (path.extension() == ".nproject")
        return platform_shell_.reveal_project_file(path);
    return platform_shell_.reveal_file(path);
}

HubShellResult GlfwHubPlatform::copy_project_path(
    const std::filesystem::path& path) {
    return platform_shell_.copy_project_path(path);
}

HubShellResult GlfwHubPlatform::reveal_log_file(
    const std::filesystem::path& path) {
    return platform_shell_.open_file(path);
}

std::optional<std::filesystem::path>
GlfwHubPlatform::choose_project_file(std::string* error) {
#ifdef _WIN32
    std::vector<wchar_t> buffer(32768, L'\0');
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = impl_ != nullptr
        ? glfwGetWin32Window(impl_->window.native_handle()) : nullptr;
    dialog.lpstrFilter = L"Nexus 项目 (*.nproject)\0*.nproject\0所有文件 (*.*)\0*.*\0\0";
    dialog.lpstrFile = buffer.data();
    dialog.nMaxFile = static_cast<DWORD>(buffer.size());
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST |
        OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
    dialog.lpstrDefExt = L"nproject";
    if (GetOpenFileNameW(&dialog) != FALSE)
        return std::filesystem::path(buffer.data()).lexically_normal();
    const DWORD code = CommDlgExtendedError();
    if (code != 0 && error)
        *error = "Project file dialog failed with code " +
            std::to_string(code);
    return std::nullopt;
#else
    if (error) *error = "Project file dialog is not implemented on this platform";
    return std::nullopt;
#endif
}

std::optional<std::filesystem::path>
GlfwHubPlatform::choose_directory(std::string* error) {
#ifdef _WIN32
    BROWSEINFOW dialog{};
    dialog.hwndOwner = impl_ != nullptr
        ? glfwGetWin32Window(impl_->window.native_handle()) : nullptr;
    dialog.lpszTitle = L"选择 Nexus 项目的保存目录";
    dialog.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE item = SHBrowseForFolderW(&dialog);
    if (item == nullptr) return std::nullopt;
    std::vector<wchar_t> buffer(32768, L'\0');
    const bool success = SHGetPathFromIDListW(item, buffer.data()) != FALSE;
    CoTaskMemFree(item);
    if (success)
        return std::filesystem::path(buffer.data()).lexically_normal();
    if (error) *error = "The selected directory could not be resolved";
    return std::nullopt;
#else
    if (error) *error = "Directory selection is not implemented on this platform";
    return std::nullopt;
#endif
}

std::optional<std::filesystem::path>
GlfwHubPlatform::choose_editor_directory(std::string* error) {
#ifdef _WIN32
    BROWSEINFOW dialog{};
    dialog.hwndOwner = impl_ != nullptr
        ? glfwGetWin32Window(impl_->window.native_handle()) : nullptr;
    dialog.lpszTitle = L"选择 Nexus Editor 安装文件夹";
    dialog.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE item = SHBrowseForFolderW(&dialog);
    if (item == nullptr) return std::nullopt;
    std::vector<wchar_t> buffer(32768, L'\0');
    const bool success = SHGetPathFromIDListW(item, buffer.data()) != FALSE;
    CoTaskMemFree(item);
    if (success)
        return std::filesystem::path(buffer.data()).lexically_normal();
    if (error) *error = "The selected Editor directory could not be resolved";
    return std::nullopt;
#else
    if (error)
        *error = "Editor directory selection is not implemented on this platform";
    return std::nullopt;
#endif
}

std::optional<std::filesystem::path>
GlfwHubPlatform::choose_editor_package(std::string* error) {
#ifdef _WIN32
    std::vector<wchar_t> buffer(32768, L'\0');
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = impl_ != nullptr
        ? glfwGetWin32Window(impl_->window.native_handle()) : nullptr;
    dialog.lpstrFilter = L"Nexus Editor Package (*.zip)\0*.zip\0\0";
    dialog.lpstrFile = buffer.data();
    dialog.nMaxFile = static_cast<DWORD>(buffer.size());
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST |
        OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
    if (GetOpenFileNameW(&dialog) != FALSE)
        return std::filesystem::path(buffer.data()).lexically_normal();
    const DWORD code = CommDlgExtendedError();
    if (code != 0 && error)
        *error = "Editor Package dialog failed with code " + std::to_string(code);
    return std::nullopt;
#else
    if (error) *error = "Editor Package selection is not implemented";
    return std::nullopt;
#endif
}

} // namespace nexus::hub
