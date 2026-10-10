#include "HubPlatform.h"

#include "../core/Utf8Path.h"
#include "../platform/window/GlfwWindow.h"
#include "HubTheme.h"
#include "HubLocalization.h"
#include "HubWidgets.h"
#include "HubProjectCard.h"
#include "HubCreateProjectForm.h"
#include "HubInstallsPage.h"
#include "HubSettingsPage.h"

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

void draw_project_card_list(const HubUiFrame& frame, HubUiActions& actions) {
    ImGui::BeginChild("##ProjectCardList", {0, 0}, false);
    widgets::VisibleProjectRows(frame.projects ? frame.projects->size() : 0, [&](size_t index) {
        const auto& project = (*frame.projects)[index];
        ImGui::PushID(project.project_uuid.c_str());
        const std::string path = core::path_to_utf8(project.project_file);
        const char* status = hub_text(HubTextId::PendingValidation);
        auto severity = widgets::BadgeKind::Neutral;
        if (!project.path_available) { status = hub_text(HubTextId::PathUnavailable); severity = widgets::BadgeKind::Warning; }
        else if (project.validation_state == HubProjectValidationState::Validating) status = hub_text(HubTextId::Validating);
        else if (project.validation_state == HubProjectValidationState::Valid) { status = hub_text(HubTextId::Ready); severity = widgets::BadgeKind::Success; }
        else if (project.validation_state == HubProjectValidationState::Invalid) { status = hub_text(HubTextId::Invalid); severity = widgets::BadgeKind::Error; }
        const auto result = widgets::ProjectCard({project.project_name, path,
            project.engine_version.empty() ? hub_text(HubTextId::NotDeclared) : project.engine_version,
            status, severity, project.project_uuid == frame.selected_project_uuid, project.path_available},
            hub_text(HubTextId::Open));
        if (result.select || result.menu) actions.selected_project_uuid = project.project_uuid;
        if (result.open) actions.open_project_uuid = project.project_uuid;
        if (result.menu) ImGui::OpenPopup("CardMenu");
        if (ImGui::BeginPopup("CardMenu")) {
            ImGui::BeginDisabled(!project.path_available);
            if (ImGui::MenuItem(hub_text(HubTextId::Open))) actions.open_project_uuid = project.project_uuid;
            ImGui::EndDisabled();
            if (ImGui::MenuItem(hub_text(HubTextId::ShowInExplorer))) actions.show_in_explorer_uuid = project.project_uuid;
            if (ImGui::MenuItem(hub_text(HubTextId::CopyPath))) actions.copy_project_path_uuid = project.project_uuid;
            if (!project.path_available && ImGui::MenuItem(hub_text(HubTextId::LocateProject))) actions.locate_project_uuid = project.project_uuid;
            ImGui::Separator();
            if (ImGui::MenuItem(hub_text(HubTextId::RemoveFromList))) actions.remove_from_list_uuid = project.project_uuid;
            ImGui::EndPopup();
        }
        ImGui::PopID();
    });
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
    ImGui::TextUnformatted("Hub 项目管理与编辑器启动工具");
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
        "Editor " + frame.hub_version;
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
    ImGui::BeginChild("##RegistryInstallsPage", {0, 0}, false,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    draw_installs_content(frame, actions, g_hub_language);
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
            if (widgets::DangerButton(hub_text(HubTextId::ReplaceRecord)))
                actions.replace_editor_version_requested = true;
            ImGui::SameLine();
            if (widgets::NormalButton(hub_text(HubTextId::KeepBoth)))
                actions.keep_both_editor_versions_requested = true;
            ImGui::SameLine();
            if (widgets::NormalButton(hub_text(HubTextId::Cancel)))
                actions.cancel_editor_version_conflict_requested = true;
            ImGui::EndPopup();
        }
    }
    ImGui::EndChild();
}

void draw_hub_settings(const HubUiFrame& frame, HubUiActions& actions) {
    ImGui::BeginChild("##SettingsPage", {0, 0}, false);
    draw_settings_content(frame, actions, g_hub_language);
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
        description.title = "Hub";
        description.width = width;
        description.height = height;
        description.require_vulkan = false;
        description.use_opengl = true;
        impl_->window.create(description);
        float x_scale = 1, y_scale = 1;
        glfwGetWindowContentScale(impl_->window.native_handle(), &x_scale, &y_scale);
        const auto minimum = HubShellLayout::calculate(0, 0, std::max(x_scale, y_scale)).minimum_window;
        glfwSetWindowSizeLimits(impl_->window.native_handle(),
            static_cast<int>(minimum.x), static_cast<int>(minimum.y),
            GLFW_DONT_CARE, GLFW_DONT_CARE);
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
    float x_scale = dpi_scale_, y_scale = dpi_scale_;
    glfwGetWindowContentScale(impl_->window.native_handle(), &x_scale, &y_scale);
    const float scale = HubTheme::sanitize_scale(std::max(x_scale, y_scale));
    if (scale != dpi_scale_ || HubTheme::dark() != frame.dark_theme) {
        dpi_scale_ = scale;
        HubTheme::apply(dpi_scale_, frame.dark_theme);
    }
    // Apply palette before NewFrame so backgrounds/popups never use the old theme.
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    g_hub_language = frame.language == "en" ? HubLanguage::EnUS : HubLanguage::ZhCN;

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
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0, 0});
    ImGui::Begin("##HubRoot", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar();

    const char* creation_popup = g_hub_language == HubLanguage::ZhCN
        ? "创建项目###CreateProject" : "Create Project###CreateProject";
    if (frame.create_project.visible) {
        if (!ImGui::IsPopupOpen(creation_popup)) {
            std::strncpy(project_name_buffer_,
                frame.create_project.project_name.c_str(),
                sizeof(project_name_buffer_) - 1);
            project_name_buffer_[sizeof(project_name_buffer_) - 1] = '\0';
            ImGui::OpenPopup(creation_popup);
        }
    }
    if (ImGui::IsPopupOpen(creation_popup)) {
        const auto& m = HubTheme::metrics();
        const auto work = ImGui::GetMainViewport()->WorkSize;
        ImGui::SetNextWindowSize({std::min(HubTheme::px(m.create_dialog_min.x), work.x - HubTheme::px(32)),
            std::min(HubTheme::px(m.create_default_height), work.y - HubTheme::px(32))}, ImGuiCond_Appearing);
        ImGui::SetNextWindowPos({viewport->WorkPos.x + work.x * 0.5f, viewport->WorkPos.y + work.y * 0.5f},
            ImGuiCond_Appearing, {0.5f, 0.5f});
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, HubTheme::px(HubTheme::metrics().dialog_padding));
    if (ImGui::BeginPopupModal(creation_popup, nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings)) {
        draw_create_project_form(frame, actions, project_name_buffer_, sizeof(project_name_buffer_), g_hub_language);
        if (actions.close_create_project_requested || !frame.create_project.visible) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();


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
            "所选 .project 属于另一个项目，原有的失效项目记录不会被修改。");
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
        ImGui::TextWrapped("“%s”已经在编辑器中打开。",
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
            navigation_.select(Page::Installs);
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

    const auto& metrics = HubTheme::metrics();
    const auto& palette = HubTheme::palette();
    const auto shell = HubShellLayout::calculate(viewport->WorkSize.x, viewport->WorkSize.y, dpi_scale_);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0, 0});
    ImGui::PushStyleColor(ImGuiCol_ChildBg, palette.sidebar);
    ImGui::BeginChild("##HubSidebar", {shell.sidebar_width, shell.height},
        ImGuiChildFlags_None);
    const ImVec2 sidebar_origin = ImGui::GetWindowPos();
    ImGui::SetCursorPos(HubTheme::px(metrics.sidebar_header_padding));
    ImGui::PushFont(nullptr, HubTheme::px(HubTheme::text_style(HubTextRole::Brand, HubTheme::dark()).size));
    ImGui::TextUnformatted("Hub");
    ImGui::PopFont();
    ImGui::SetCursorPosX(HubTheme::px(metrics.sidebar_header_padding.x));
    ImGui::PushStyleColor(ImGuiCol_Text, palette.text_muted);
    ImGui::TextUnformatted(hub_text(HubTextId::HubBrandSubtitle));
    ImGui::PopStyleColor();
    ImGui::Dummy({0, HubTheme::px(metrics.brand_bottom_gap)});
    ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2{0, 0.5f});
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{HubTheme::px(metrics.navigation_padding), 0});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{0, HubTheme::px(metrics.navigation_gap)});
    for (const auto& item : hub_navigation) {
        ImGui::PushID(static_cast<int>(item.page));
        ImGui::SetCursorPosX(HubTheme::px(metrics.navigation_margin));
        const bool selected = navigation_.page() == item.page;
        const auto normal = HubTheme::navigation_style(selected ? HubControlState::Selected : HubControlState::Normal, HubTheme::dark());
        const auto hover = HubTheme::navigation_style(selected ? HubControlState::Selected : HubControlState::Hovered, HubTheme::dark());
        ImGui::PushStyleColor(ImGuiCol_Text, normal.text);
        ImGui::PushStyleColor(ImGuiCol_Button, normal.background);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hover.background);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, hover.background);
        if (ImGui::Button(hub_text(item.text),
            {std::max(1.0f, shell.sidebar_width - HubTheme::px(2 * metrics.navigation_margin)),
             HubTheme::px(metrics.navigation_height)})) navigation_.select(item.page);
        ImGui::PopStyleColor(4);
        ImGui::PopID();
    }
    ImGui::PopStyleVar(3);
    ImGui::GetWindowDrawList()->AddLine(
        {sidebar_origin.x + shell.sidebar_width - 1, sidebar_origin.y},
        {sidebar_origin.x + shell.sidebar_width - 1, sidebar_origin.y + shell.height},
        ImGui::ColorConvertFloat4ToU32(palette.sidebar_border), HubTheme::px(metrics.border_width));
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    ImGui::SameLine(0, 0);
    const auto padding = navigation_.page() == Page::Settings
        ? metrics.settings_padding : metrics.content_padding;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, HubTheme::px(padding));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, palette.background);
    ImGui::BeginChild("##HubMain", {0.0f, shell.height}, ImGuiChildFlags_AlwaysUseWindowPadding);
    if (navigation_.page() == Page::Installs) {
        draw_hub_installs(frame, actions);
    } else if (navigation_.page() == Page::Settings) {
        draw_hub_settings(frame, actions);
    } else {
    const HubProjectViewModel* selected_project = nullptr;
    if (frame.projects != nullptr && !frame.selected_project_uuid.empty()) {
        const auto selected = std::find_if(frame.projects->begin(), frame.projects->end(),
            [&](const HubProjectViewModel& project) { return project.project_uuid == frame.selected_project_uuid; });
        if (selected != frame.projects->end()) selected_project = &*selected;
    }
    const bool can_launch = selected_project && selected_project->path_available &&
        selected_project->validation_state != HubProjectValidationState::Invalid;
    const auto header = widgets::ProjectsHeader(hub_text(HubTextId::Projects),
        hub_text(HubTextId::ProjectPageSubtitle), hub_text(HubTextId::OpenProject),
        hub_text(HubTextId::NewProject), hub_text(HubTextId::LaunchProject), can_launch,
        hub_text(HubTextId::SearchProjectName), search_buffer_, sizeof(search_buffer_));
    if (header.open) actions.open_project_requested = true;
    if (header.create) actions.new_project_requested = true;
    if (header.launch && can_launch) actions.open_project_uuid = selected_project->project_uuid;
    if (header.search_changed) actions.search_query = std::string(search_buffer_);
    if (frame.notices != nullptr) {
        for (const auto& notice : *frame.notices) {
            const auto kind = notice.severity == HubNoticeSeverity::Error
                ? widgets::BadgeKind::Error
                : notice.severity == HubNoticeSeverity::Warning
                    ? widgets::BadgeKind::Warning
                    : widgets::BadgeKind::Neutral;
            ImGui::PushID(static_cast<int>(notice.notice_id));
            {
            widgets::CardSurface surface("##HubNotice", {0, HubTheme::px(metrics.notice_height)});
            widgets::StatusBadge(notice.title.c_str(), kind);
            ImGui::TextDisabled("%s", notice.message.c_str());
            ImGui::SameLine(ImGui::GetContentRegionMax().x - HubTheme::px(24.0f));
            if (ImGui::SmallButton("x"))
                actions.dismiss_notice_id = notice.notice_id;
            }
            ImGui::PopID();
        }
    }
    if (frame.errors != nullptr) {
        for (const auto& error : *frame.errors) {
            ImGui::PushID(static_cast<int>(error.error_id));
            {
            widgets::CardSurface surface("##HubError", {0, HubTheme::px(metrics.error_height)});
            widgets::StatusBadge(error.title.c_str(), widgets::BadgeKind::Error);
            if (error.repeat_count > 1)
                ImGui::TextDisabled("%s  x%u", error.message.c_str(),
                    error.repeat_count);
            else
                ImGui::TextDisabled("%s", error.message.c_str());
            if (widgets::NormalButton(hub_text(HubTextId::CopyDetails)))
                ImGui::SetClipboardText(error.details.c_str());
            widgets::ButtonContinuation(hub_text(HubTextId::OpenLog));
            if (widgets::NormalButton(hub_text(HubTextId::OpenLog), {}, !error.log_file.empty()))
                actions.open_error_log_id = error.error_id;
            ImGui::SameLine(ImGui::GetContentRegionMax().x - HubTheme::px(24.0f));
            if (ImGui::SmallButton("x"))
                actions.dismiss_error_id = error.error_id;
            }
            ImGui::PopID();
        }
    }

    if (selected_project != nullptr &&
        (!selected_project->path_available ||
         selected_project->validation_state ==
            HubProjectValidationState::Invalid)) {
        widgets::CardSurface surface("##SelectedProjectState", {0, HubTheme::px(metrics.notice_height)});
        widgets::StatusBadge(selected_project->path_available
            ? hub_text(HubTextId::ProjectValidationFailed)
            : hub_text(HubTextId::ProjectPathUnavailable), widgets::BadgeKind::Warning);
        ImGui::TextDisabled("%s",
            selected_project->error_message.empty()
                ? hub_text(HubTextId::RelocateProjectHint)
                : selected_project->error_message.c_str());
    }

    const size_t project_count = frame.projects == nullptr
        ? 0 : frame.projects->size();

    if (project_count == 0) {
        const bool no_history = frame.total_project_count == 0;
        const char* empty_text = no_history
            ? hub_text(HubTextId::NoRecentProjects)
            : hub_text(HubTextId::NoProjectsMatchTheSearch);
        widgets::EmptyState(empty_text, hub_text(no_history
            ? HubTextId::NoProjectsDescription : HubTextId::NoSearchResultsDescription));
        ImGui::Dummy({0.0f, HubTheme::px(10.0f)});
        if (no_history) {
            const float buttons_width = widgets::ButtonSize(hub_text(HubTextId::CreateProject)).x +
                widgets::ButtonSize(hub_text(HubTextId::OpenExistingProject)).x + ImGui::GetStyle().ItemSpacing.x;
            ImGui::SetCursorPosX(std::max(
                0.0f, (ImGui::GetContentRegionAvail().x - buttons_width) * 0.5f));
            if (widgets::PrimaryButton(hub_text(HubTextId::CreateProject)))
                actions.new_project_requested = true;
            widgets::ButtonContinuation(hub_text(HubTextId::OpenExistingProject));
            if (widgets::NormalButton(hub_text(HubTextId::OpenExistingProject)))
                actions.open_project_requested = true;
        } else {
            const float button_width = widgets::ButtonSize(hub_text(HubTextId::ClearSearch)).x;
            ImGui::SetCursorPosX(std::max(
                0.0f, (ImGui::GetContentRegionAvail().x - button_width) * 0.5f));
            if (widgets::NormalButton(hub_text(HubTextId::ClearSearch)))
                actions.clear_search_requested = true;
        }
    } else {
        draw_project_card_list(frame, actions);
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
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(); // square outer panels
    ImGui::End();

    ImGui::Render();
    int width = 0;
    int height = 0;
    glfwGetFramebufferSize(impl_->window.native_handle(), &width, &height);
    glViewport(0, 0, width, height);
    const auto clear = HubTheme::palette().background;
    glClearColor(clear.x, clear.y, clear.z, clear.w);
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
    if (path.extension() == ".project")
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
    dialog.lpstrFilter = L"项目 (*.project)\0*.project\0所有文件 (*.*)\0*.*\0\0";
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
    dialog.lpszTitle = L"选择项目的保存目录";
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
    dialog.lpszTitle = L"选择编辑器安装文件夹";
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
    dialog.lpstrFilter = L"Editor Package (*.zip)\0*.zip\0\0";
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
