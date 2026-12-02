#include "../../src/hub/HubWidgets.h"
#include "../../src/hub/HubFonts.h"
#include "../../src/hub/HubLocalization.h"
#include "../../src/hub/HubProjectCard.h"
#include "../../src/hub/HubCreateProjectForm.h"
#include "../../src/hub/HubInstallsPage.h"
#include "../../src/hub/HubSettingsPage.h"
#include "../../src/hub/HubShellLayout.h"
#include <imgui_internal.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <chrono>
#include <cstring>
#ifdef _WIN32
#include <crtdbg.h>
#endif

using namespace sentwin::hub;
namespace core = sentwin::core;
static void check(bool value, const char* message) {
    if (!value) { std::fprintf(stderr, "Hub widget test failed: %s\n", message); std::exit(1); }
}
static bool near(float a, float b) { return std::abs(a - b) < 1.1f; }
static bool different(ImVec4 a, ImVec4 b) { return a.x != b.x || a.y != b.y || a.z != b.z; }
static void load_hub_test_fonts(ImGuiIO& io, float size) {
    const auto root = std::filesystem::path(SENTWIN_TEST_SOURCE_ROOT) / "assets/hub/fonts";
    static ImVector<ImWchar> ranges;
    ImFontGlyphRangesBuilder builder;
    builder.AddRanges(io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
    builder.AddText("SenTwin森境三维数字孪生平台");
    builder.BuildRanges(&ranges);
    const auto medium = root / "SourceHanSansSC-Medium.otf";
    const auto bold = root / "SourceHanSansSC-Bold.otf";
    io.FontDefault = load_hub_interface_font(*io.Fonts, medium.string().c_str(), size, ranges.Data);
    const auto brand = io.Fonts->AddFontFromFileTTF(bold.string().c_str(), size, nullptr, ranges.Data);
    check(io.FontDefault && brand && io.FontDefault != brand, "Source Han Sans Medium and Bold load without Windows font fallback");
    check(io.FontDefault->Sources.Size == 2 && brand->Sources.Size == 1,
          "Only interface text merges enlarged Latin; SenTwin keeps its original font");
    check(io.FontDefault->Sources[0]->ExtraSizeScale == 1.0f &&
          io.FontDefault->Sources[1]->ExtraSizeScale > 1.12f,
          "CJK stays unchanged while Latin uses the two-pixel base-size increase");
}
static void acknowledge_cpu_atlas() {
    // Fake renderer acknowledgement for headless geometry tests, NOT GPU validation.
    for (auto* texture : ImGui::GetPlatformIO().Textures) {
        if (texture->Status == ImTextureStatus_WantCreate) texture->SetTexID(1);
        if (texture->Status == ImTextureStatus_WantCreate || texture->Status == ImTextureStatus_WantUpdates)
            texture->SetStatus(ImTextureStatus_OK);
    }
}
static void draw_case(float dpi, bool dark, HubLanguage language) {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO(); io.IniFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ImGui::GetPlatformIO().Renderer_TextureMaxWidth = 4096;
    ImGui::GetPlatformIO().Renderer_TextureMaxHeight = 4096;
    io.DisplaySize = {1200 * dpi, 1000 * dpi}; io.DeltaTime = 1.0f / 60;
    load_hub_test_fonts(io, 13 * dpi);
    HubTheme::apply(dpi, dark);
    const ImVec2 open_native{17 * dpi, 17 * dpi};
    const auto header_icon = widgets::ProjectOpenIconSize(open_native, 36 * dpi);
    const auto row_icon = widgets::ProjectOpenIconSize(open_native, 30 * dpi);
    check(std::abs(header_icon.y - open_native.y) < 0.001f, "header Open icon unchanged");
    check(row_icon.y < header_icon.y && std::abs(row_icon.y / (30 * dpi) - header_icon.y / (36 * dpi)) < 0.001f,
        "row Open icon matches header button proportions");
    check(widgets::ProjectOpenIconSize(open_native, 0).y == 0, "zero-height icon safe");
    const char* label = HubLocalizationCatalog::text(language, HubTextId::OpenProject).data();
    ImVec2 click{}, disabled_click{}, search_click{}, first_position{}, first_size{};
    int callbacks = 0;
    char search[32]{};
    // Warm up the window and hover state before injecting a button press.
    for (int frame = 0; frame < 13; ++frame) {
        const auto target = frame >= 8 ? search_click : frame >= 5 ? disabled_click : click;
        io.AddMousePosEvent(frame ? target.x : -100, frame ? target.y : -100);
        if (frame == 2) io.AddMouseButtonEvent(0, true);
        if (frame == 3) io.AddMouseButtonEvent(0, false);
        if (frame == 6 || frame == 9) io.AddMouseButtonEvent(0, true);
        if (frame == 7 || frame == 10) io.AddMouseButtonEvent(0, false);
        if (frame == 11) io.AddInputCharactersUTF8("中文");
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({20 * dpi, 20 * dpi}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({1000 * dpi, 900 * dpi}, ImGuiCond_Always);
        ImGui::Begin("Widget contracts", nullptr, ImGuiWindowFlags_NoSavedSettings);
        const auto old_style = ImGui::GetStyle();
        const float old_font = ImGui::GetFontSize();
        check(ImGui::GetFontBaked()->FindGlyphNoFallback(0x4e2d) != nullptr, "Chinese glyph does not use missing fallback");
        widgets::PageHeader(HubLocalizationCatalog::text(language, HubTextId::Projects).data(),
            HubLocalizationCatalog::text(language, HubTextId::ProjectPageSubtitle).data());
        if (widgets::NormalButton(label)) ++callbacks;
        const auto low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax();
        click = {(low.x + high.x) / 2, (low.y + high.y) / 2};
        check(near(high.y - low.y, 48 * dpi), "normal button height scales once");
        ImGui::SameLine();
        check(!widgets::PrimaryButton("Disabled / 禁用", {}, false), "disabled primary no callback");
        const auto disabled_low = ImGui::GetItemRectMin(), disabled_high = ImGui::GetItemRectMax();
        disabled_click = {(disabled_low.x + disabled_high.x) / 2, (disabled_low.y + disabled_high.y) / 2};
        widgets::DangerButton("Remove / 移除");
        const bool search_changed = widgets::SearchField("##search", "Search / 搜索", search, sizeof(search), 300 * dpi);
        check(search_changed == (frame == 11), "search only reports actual edit");
        const auto search_low = ImGui::GetItemRectMin(), search_high = ImGui::GetItemRectMax();
        search_click = {(search_low.x + search_high.x) / 2, (search_low.y + search_high.y) / 2};
        check(near(ImGui::GetItemRectMax().y - ImGui::GetItemRectMin().y, 48 * dpi), "search height");
        widgets::StatusBadge("Missing / 缺失", widgets::BadgeKind::Warning);
        ImGui::SetCursorPos({20 * dpi, 300 * dpi});
        {
            widgets::CardSurface surface("A", {300 * dpi, 80 * dpi}, frame < 2);
            if (!frame) { first_position = ImGui::GetWindowPos(); first_size = ImGui::GetWindowSize(); }
            check(near(ImGui::GetWindowPos().y, first_position.y), "card hit geometry never lifts");
            check(near(ImGui::GetWindowSize().y, first_size.y), "card size never animates");
            const auto border = ImGui::GetStyleColorVec4(ImGuiCol_Border);
            check((!different(border, HubTheme::palette().accent)) == (frame < 2), "A selection ring immediate");
            widgets::Text("Project / 项目", HubTextRole::CardName);
        }
        ImGui::SameLine();
        {
            widgets::CardSurface surface("B", {300 * dpi, 80 * dpi}, frame >= 2);
            const auto border = ImGui::GetStyleColorVec4(ImGuiCol_Border);
            check((!different(border, HubTheme::palette().accent)) == (frame >= 2), "only B has selected ring after switch");
        }
        const int spinner_before = ImGui::GetWindowDrawList()->VtxBuffer.Size;
        widgets::StartupSpinner();
        check(ImGui::GetWindowDrawList()->VtxBuffer.Size > spinner_before, "Startup spinner produces arc geometry");
        check(near(ImGui::GetItemRectSize().y, HubTheme::px(HubTheme::metrics().startup_spinner_diameter)), "Spinner scales with DPI");
        check(ImGui::GetItemID() == 0, "Spinner does not capture input");
        widgets::EmptyState("Empty / 空列表", "Create or open a project / 创建或打开项目");
        check(near(ImGui::GetFontSize(), old_font), "font stack restored");
        check(ImGui::GetStyle().FramePadding.x == old_style.FramePadding.x, "style stack restored");
        for (int i = 0; i < ImGuiCol_COUNT; ++i)
            check(!different(ImGui::GetStyle().Colors[i], old_style.Colors[i]), "colour stack restored");
        // Exercise the production Projects header at wide and minimum-window widths.
        ImGui::SetCursorPos({20 * dpi, 600 * dpi});
        ImGui::BeginChild("Projects header", {(frame % 2 ? 600.0f : 900.0f) * dpi, 220 * dpi});
        const auto origin = ImGui::GetCursorScreenPos();
        const float available = ImGui::GetContentRegionAvail().x;
        char header_search[16]{};
        const auto header = widgets::ProjectsHeader(
            HubLocalizationCatalog::text(language, HubTextId::Projects).data(),
            HubLocalizationCatalog::text(language, HubTextId::ProjectPageSubtitle).data(),
            label, HubLocalizationCatalog::text(language, HubTextId::NewProject).data(),
            HubLocalizationCatalog::text(language, HubTextId::LaunchProject).data(), false,
            "Search", header_search, sizeof(header_search));
        const auto search_min = header.search_min, search_max = header.search_max;
        check(search_max.x > search_min.x && search_max.x - search_min.x <= 316 * dpi + 1, "Projects search adapts to toolbar width");
        check(near(search_max.y - search_min.y, 36 * dpi), "project toolbar search height");
        check(search_max.x <= origin.x + available, "Projects search fits toolbar");
        check(search_min.y >= origin.y, "search stays inside header");
        check(search_min.y >= header.title_max.y || search_min.x >= header.title_max.x, "subtitle never overlaps toolbar or wraps into a narrow column");
        check(!header.open && !header.create && !header.launch && !header.search_changed, "idle header dispatches no business intent");
        check(!std::string_view(HubLocalizationCatalog::text(language, HubTextId::NoProjectsDescription)).empty(), "empty history description");
        check(HubLocalizationCatalog::text(language, HubTextId::NoProjectsDescription) !=
            HubLocalizationCatalog::text(language, HubTextId::NoSearchResultsDescription), "distinct empty and filtered hints");
        const auto card = widgets::ProjectCard({"中文 / Project", "E:/中文项目/long-path/Example.project", "0.1.0", "Missing",
            widgets::BadgeKind::Warning, true, false}, label);
        check(near(card.body_max.y - card.body_min.y, 56 * dpi), "project row height scales once");
        check(near(card.open_max.y - card.open_min.y, 30 * dpi), "project Open height scales once");
        check(card.body_max.x < card.open_min.x && !card.open, "missing project safe at each DPI");
        ImGui::EndChild();
        ImGui::End(); ImGui::Render(); acknowledge_cpu_atlas();
    }
    check(callbacks == 1, "normal button callback once on release");
    check(std::string_view(search) == "中文", "UTF-8 search edit preserved");
    ImGui::DestroyContext();
}
static void create_form_case(float dpi, HubLanguage language, int scenario) {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO(); io.IniFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ImGui::GetPlatformIO().Renderer_TextureMaxWidth = 4096;
    ImGui::GetPlatformIO().Renderer_TextureMaxHeight = 4096;
    io.DisplaySize = {1000 * dpi, 800 * dpi}; io.DeltaTime = 1.0f / 60;
    load_hub_test_fonts(io, 13 * dpi);
    HubTheme::apply(dpi, false);
    HubUiFrame model;
    model.create_project.project_name = "中文测试项目";
    model.create_project.parent_directory = std::filesystem::path(L"E:/中文 测试目录");
    model.create_project.project_root = model.create_project.parent_directory / L"中文测试项目";
    model.create_project.project_file = model.create_project.project_root / L"中文测试项目.project";
    model.create_project.can_create = scenario == 0 || scenario == 2;
    model.create_project.validation_message = scenario == 1 ? "Invalid name: select a valid name" : scenario == 3 ? "No valid Editor version is selected" : "Ready to create";
    model.create_project.validation_field = scenario == 1 ? HubCreateProjectField::Name : scenario == 3 ? HubCreateProjectField::Editor : HubCreateProjectField::None;
    HubEditorInstallationViewModel editor; editor.editor_id = "test-editor"; editor.version = "0.1.0"; editor.platform = "Windows"; editor.architecture = "x64";
    if (scenario != 3) model.create_project.available_editors.push_back(editor);
    model.create_project.editor_installation_id = "test-editor";
    char name[128] = "中文测试项目";
    ImVec2 target{};
    int creates = 0, cancels = 0;
    for (int frame = 0; frame < 7; ++frame) {
        io.AddMousePosEvent(frame ? target.x : -100, frame ? target.y : -100);
        if (frame == 2) io.AddMouseButtonEvent(0, true);
        if (frame == 3) io.AddMouseButtonEvent(0, false);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({10 * dpi, 10 * dpi}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({560 * dpi, 600 * dpi}, ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, HubTheme::px(HubTheme::metrics().dialog_padding));
        ImGui::Begin("Create form", nullptr, ImGuiWindowFlags_NoSavedSettings);
        HubUiActions actions;
        const auto geometry = draw_create_project_form(model, actions, name, sizeof(name), language);
        const auto lo = scenario == 2 ? geometry.cancel_min : geometry.create_min;
        const auto hi = scenario == 2 ? geometry.cancel_max : geometry.create_max;
        target = {(lo.x + hi.x) / 2, (lo.y + hi.y) / 2};
        check(near(geometry.create_max.y - geometry.create_min.y, 36 * dpi), "Create dialog button 36px");
        check(near(geometry.cancel_max.y - geometry.cancel_min.y, 36 * dpi), "Cancel dialog button 36px");
        check(geometry.cancel_max.x < geometry.create_min.x, "Cancel then Create disjoint");
        check(geometry.create_max.y <= ImGui::GetWindowPos().y + ImGui::GetWindowHeight(), "footer remains visible");
        creates += actions.create_project_requested; cancels += actions.close_create_project_requested;
        check(!actions.browse_project_parent_requested, "draw does not open OS picker itself");
        ImGui::End(); ImGui::PopStyleVar(); ImGui::Render(); acknowledge_cpu_atlas();
    }
    check(creates == (scenario == 0 ? 1 : 0), "valid create once, invalid/no Editor blocked, cancel no create");
    check(cancels == (scenario == 2 ? 1 : 0), "cancel returns one close intent");
    check(std::string_view(name) == "中文测试项目", "Chinese form data preserved");
    ImGui::DestroyContext();
}
static void installs_case(float dpi, HubLanguage language, int scenario) {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO(); io.IniFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ImGui::GetPlatformIO().Renderer_TextureMaxWidth = 4096;
    ImGui::GetPlatformIO().Renderer_TextureMaxHeight = 4096;
    io.DisplaySize = {1000 * dpi, 800 * dpi}; io.DeltaTime = 1.0f / 60;
    load_hub_test_fonts(io, 13 * dpi);
    HubTheme::apply(dpi, false);
    HubUiFrame model;
    model.editors_root = std::filesystem::path(L"E:/中文安装 目录/Editors");
    model.editor_registry_file = model.editors_root / "Registry.json";
    std::vector<HubEditorInstallationViewModel> editors;
    if (scenario != 0) for (int i = 0; i < 1000; ++i) {
        HubEditorInstallationViewModel value;
        value.editor_id = std::to_string(i); value.version = "0.1." + std::to_string(i);
        value.platform = "Windows"; value.architecture = "x64";
        value.installation_root = model.editors_root / L"很长的中文路径/Editor";
        value.validation_state = i % 4 == 0 ? EditorInstallationValidationState::Valid : i % 4 == 1 ? EditorInstallationValidationState::ExecutableMissing : i % 4 == 2 ? EditorInstallationValidationState::InvalidVersion : EditorInstallationValidationState::Unchecked;
        value.managed_installation = i % 2 == 0;
        value.error_message = "Cached registry validation detail";
        editors.push_back(std::move(value));
    }
    model.editor_installations = &editors;
    std::vector<HubTaskViewModel> tasks;
    if (scenario >= 2) {
        HubTaskViewModel task; task.task_id = 5; task.type = HubTaskType::EditorInstall;
        task.state = scenario == 2 ? HubTaskState::Running : HubTaskState::Failed;
        task.display_name = "Installing Editor / 正在安装"; task.progress = 0.5f; task.error = "Damaged package / 安装包损坏";
        tasks.push_back(task);
    }
    model.tasks = &tasks;
    ImVec2 target{}; int install_clicks = 0;
    for (int frame = 0; frame < 7; ++frame) {
        io.AddMousePosEvent(frame ? target.x : -100, frame ? target.y : -100);
        if (frame == 2) io.AddMouseButtonEvent(0, true);
        if (frame == 3) io.AddMouseButtonEvent(0, false);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({10 * dpi, 10 * dpi}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({616 * dpi, 640 * dpi}, ImGuiCond_Always);
        ImGui::Begin("Installs tests", nullptr, ImGuiWindowFlags_NoSavedSettings);
        auto* page = ImGui::GetCurrentWindow();
        HubUiActions actions;
        const auto stats = draw_installs_content(model, actions, language);
        check(near(stats.locate_max.y - stats.locate_min.y, 36 * dpi), "Installs Locate windowed height");
        check(near(stats.install_max.y - stats.install_min.y, 36 * dpi), "Installs Install windowed height");
        check(stats.install_max.x < stats.locate_min.x, "Locate before Install, disjoint");
        check(stats.drawn_rows == 0 ? editors.empty() : stats.drawn_rows < 15, "empty or clipped multiversion list");
        check(stats.active_install_tasks == (scenario == 2 ? 1 : 0), "cached install state shown");
        for (auto* child : page->DC.ChildWindows) {
            if (std::strstr(child->Name, "EditorEnvironment")) check(!child->ScrollbarY, "environment no internal scrollbar");
            if (std::strstr(child->Name, "InstalledVersionList") && !editors.empty()) check(child->DC.ChildWindows.empty(), "version rows do not create scrolling child windows");
        }
        target = {(stats.install_min.x + stats.install_max.x) / 2, (stats.install_min.y + stats.install_max.y) / 2};
        install_clicks += actions.install_editor_package_requested;
        check(!actions.locate_editor_requested && !actions.remove_editor_installation_id && !actions.uninstall_editor_installation_id, "idle page does not mutate registry or uninstall");
        ImGui::End(); ImGui::Render(); acknowledge_cpu_atlas();
    }
    check(install_clicks == 1, "Install returns one existing service intent");
    ImGui::DestroyContext();
}
static void settings_case(float dpi, HubLanguage language) {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO(); io.IniFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ImGui::GetPlatformIO().Renderer_TextureMaxWidth = 4096;
    ImGui::GetPlatformIO().Renderer_TextureMaxHeight = 4096;
    io.DisplaySize = {1000 * dpi, 800 * dpi}; io.DeltaTime = 1.0f / 60;
    load_hub_test_fonts(io, 13 * dpi);
    HubUiFrame model;
    model.language = language == HubLanguage::EnUS ? "en" : "zh";
    model.editors_root = std::filesystem::path(L"E:/中文 安装目录/很长的目录名称/Editors");
    model.editor_registry_file = model.editors_root / "Registry.json";
    model.editor_executable = model.editors_root / "SenTwinEditor.exe";
    model.hub_version = "0.1.0"; model.development_editor_available = true;
    ImVec2 previous_theme_size{};
    for (int frame = 0; frame < 8; ++frame) {
        model.dark_theme = frame % 2 == 0;
        HubTheme::apply(dpi, model.dark_theme); // production applies before NewFrame
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({10 * dpi, 10 * dpi}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({616 * dpi, 680 * dpi}, ImGuiCond_Always);
        ImGui::Begin("Settings test", nullptr, ImGuiWindowFlags_NoSavedSettings);
        auto* page = ImGui::GetCurrentWindow();
        HubUiActions actions;
        const auto geometry = draw_settings_content(model, actions, language);
        const ImVec2 size{geometry.theme_max.x - geometry.theme_min.x, geometry.theme_max.y - geometry.theme_min.y};
        if (frame) check(near(size.x, previous_theme_size.x) && near(size.y, previous_theme_size.y), "theme switching does not accumulate DPI or change combo geometry");
        previous_theme_size = size;
        check(HubTheme::dark() == model.dark_theme, "saved theme applied before draw");
        check(!different(ImGui::GetStyleColorVec4(ImGuiCol_WindowBg), HubTheme::palette().background), "root has new theme colour");
        check(!different(ImGui::GetStyleColorVec4(ImGuiCol_PopupBg), HubTheme::palette().surface), "popups have new theme colour");
        check(page->DC.ChildWindows.empty(), "settings rows do not trap wheel input in nested scrolling windows");
        bool surface_colour = false, row_colour = false;
        for (const auto& vertex : page->DrawList->VtxBuffer) {
            surface_colour |= vertex.col == ImGui::ColorConvertFloat4ToU32(HubTheme::palette().surface);
            row_colour |= vertex.col == ImGui::ColorConvertFloat4ToU32(HubTheme::palette().input);
        }
        check(surface_colour && row_colour, "settings page and row surfaces repaint with the new theme");
        check(!actions.language && !actions.dark_theme && !actions.automatic_editor_scan && !actions.rescan_editors_requested, "idle settings drawing has no disk/settings actions");
        check(HubLocalizationCatalog::complete(language), "all existing language strings complete");
        ImGui::End(); ImGui::Render(); acknowledge_cpu_atlas();
    }
    ImGui::DestroyContext();
}
static void project_list_case() {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO(); io.IniFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ImGui::GetPlatformIO().Renderer_TextureMaxWidth = 4096;
    ImGui::GetPlatformIO().Renderer_TextureMaxHeight = 4096;
    io.DisplaySize = {1200, 800}; io.DeltaTime = 0.1f;
    load_hub_test_fonts(io, 13);
    HubTheme::apply(1, false);
    ImVec2 body{}, open{};
    int opens = 0, selections = 0, max_visible = 0;
    const auto start = std::chrono::steady_clock::now();
    for (int frame = 0; frame < 26; ++frame) {
        const auto target = frame < 8 ? body : open;
        io.AddMousePosEvent(frame ? target.x : -100, frame ? target.y : -100);
        if (frame == 2 || frame == 4 || frame == 10 || frame == 12 || frame == 20 || frame == 22) io.AddMouseButtonEvent(0, true);
        if (frame == 3 || frame == 5 || frame == 11 || frame == 13 || frame == 21 || frame == 23) io.AddMouseButtonEvent(0, false);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({10, 10}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({1000, 500}, ImGuiCond_Always);
        ImGui::Begin("Project rows", nullptr, ImGuiWindowFlags_NoSavedSettings);
        const std::string name = "中文项目名称中文项目名称中文项目名称中文项目名称";
        const std::string path = "E:/中文项目/very-long-directory/very-long-directory/very-long-directory/Example.project";
        const auto clipped = widgets::ProjectCardEllipsis(name, 100);
        check(ImGui::CalcTextSize(clipped.c_str()).x <= 100, "Chinese ellipsis fits");
        check(clipped.ends_with("..."), "Chinese name is ellipsized");
        check((clipped.size() - 3) % 3 == 0, "Chinese UTF-8 codepoints never split");
        check(widgets::ProjectCardEllipsis(path, 0).empty(), "zero width safe");
        check(widgets::ProjectCardEllipsis("short", 200) == "short", "short text unchanged");
        const auto row = widgets::ProjectCard({name, path, "0.1.0", frame < 18 ? "Ready" : "Missing",
            widgets::BadgeKind::Warning, true, frame < 18}, "Open");
        body = {(row.body_min.x + row.body_max.x) / 2, (row.body_min.y + row.body_max.y) / 2};
        open = {(row.open_min.x + row.open_max.x) / 2, (row.open_min.y + row.open_max.y) / 2};
        check(near(row.body_max.y - row.body_min.y, 56), "reference row height");
        check(row.body_max.x < row.open_min.x, "body and Open hit regions disjoint");
        opens += row.open; selections += row.select;
        ImGui::BeginChild("large list", {0, 300});
        check(widgets::VisibleProjectRows(0, [](size_t) { check(false, "empty list callback"); }) == 0, "empty list safe");
        const int visible = widgets::VisibleProjectRows(10000, [&](size_t index) {
            check(index < 10000, "clipped index in bounds");
            ImGui::PushID(static_cast<int>(index));
            widgets::ProjectCard({name, path, "0.1.0", "Ready", widgets::BadgeKind::Success, index == 42, true}, "Open");
            ImGui::PopID();
        });
        max_visible = std::max(max_visible, visible);
        check(visible > 0 && visible < 10, "10000 rows submit only viewport rows");
        if (frame == 15) ImGui::SetScrollY(500000);
        ImGui::EndChild();
        ImGui::End(); ImGui::Render(); acknowledge_cpu_atlas();
    }
    check(opens == 2, "body double-click once + Open double-click once + missing zero");
    check(selections == 3, "body clicks and Open do not double-select");
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::printf("Project list: 10000 records, max %d submitted rows, 26 test frames %.2fms (headless, including font work)\n", max_visible, ms);
    ImGui::DestroyContext();
}
int main() {
#ifdef _WIN32
    // CTest must receive assertion diagnostics instead of waiting on a CRT dialog.
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    project_list_case();
    for (float dpi : {1.0f, 1.25f, 1.5f, 2.0f}) for (auto language : {HubLanguage::ZhCN, HubLanguage::EnUS}) settings_case(dpi, language);
    for (float dpi : {1.0f, 1.25f, 1.5f, 2.0f}) for (auto language : {HubLanguage::ZhCN, HubLanguage::EnUS})
    check(installation_display_state(EditorInstallationValidationState::Valid) == HubInstallationDisplayState::Available, "available install state");
    check(installation_display_state(EditorInstallationValidationState::Unchecked) == HubInstallationDisplayState::Pending, "unchecked not mislabelled damaged");
    check(installation_display_state(EditorInstallationValidationState::ExecutableMissing) == HubInstallationDisplayState::Missing, "missing install state");
    check(installation_display_state(EditorInstallationValidationState::InvalidVersion) == HubInstallationDisplayState::Damaged, "damaged install state");
    for (float dpi : {1.0f, 1.25f, 1.5f, 2.0f}) for (auto language : {HubLanguage::ZhCN, HubLanguage::EnUS})
        for (int scenario = 0; scenario < 4; ++scenario) installs_case(dpi, language, scenario);
    check(creation_error_field(core::ProjectCreationError::InvalidProjectName) == HubCreateProjectField::Name, "name error near name");
    check(creation_error_field(core::ProjectCreationError::DestinationNotEmpty) == HubCreateProjectField::ParentDirectory, "duplicate destination near location");
    check(creation_error_field(core::ProjectCreationError::InvalidParentDirectory) == HubCreateProjectField::ParentDirectory, "parent error near location");
    check(creation_error_field(core::ProjectCreationError::TemplateCopyFailed) == HubCreateProjectField::Template, "template failure near template");
    check(creation_error_field(core::ProjectCreationError::PublishFailed) == HubCreateProjectField::General, "transaction failure summary");
    for (float dpi : {1.0f, 1.25f, 1.5f, 2.0f}) for (auto language : {HubLanguage::ZhCN, HubLanguage::EnUS})
        for (int scenario = 0; scenario < 4; ++scenario) create_form_case(dpi, language, scenario);
    for (bool dark : {false, true}) {
        const HubControlState states[]{HubControlState::Normal, HubControlState::Hovered,
            HubControlState::Pressed, HubControlState::Selected, HubControlState::Disabled};
        for (auto a : states) for (auto b : states) if (a != b) {
            check(different(HubTheme::card_style(a, dark).background, HubTheme::card_style(b, dark).background), "distinct card state backgrounds");
            check(different(HubTheme::input_style(a, dark).background, HubTheme::input_style(b, dark).background), "distinct input state backgrounds");
            for (auto kind : {HubButtonKind::Primary, HubButtonKind::Secondary, HubButtonKind::Danger})
                check(different(HubTheme::button_style(kind, a, dark).background, HubTheme::button_style(kind, b, dark).background), "distinct button state backgrounds");
        }
        check(widgets::SurfaceState(true, false, true, true) == HubControlState::Pressed, "pressed resolution");
        check(widgets::SurfaceState(true, true, true, true) == HubControlState::Selected, "selected authoritative");
        check(widgets::SurfaceState(false, true, true, true) == HubControlState::Disabled, "disabled precedence");
        for (float dpi : {1.0f, 1.25f, 1.5f, 2.0f}) for (auto lang : {HubLanguage::ZhCN, HubLanguage::EnUS}) draw_case(dpi, dark, lang);
    }
    std::puts("Hub widgets: 16 theme/language/DPI cases, real font metrics, state, callback and fixed geometry passed");
}
