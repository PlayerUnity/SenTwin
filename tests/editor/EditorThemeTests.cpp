#include "editor/EditorTheme.h"
#include "editor/SceneViewPresentation.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <limits>

namespace {
void check(bool condition, const char* message) {
    if (!condition) { std::fprintf(stderr, "Editor theme: %s\n", message); std::exit(1); }
}
bool equal(ImVec4 a, ImVec4 b) {
    return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}
float encode(float value) {
    return value <= 0.0031308f ? value * 12.92f : 1.055f * std::pow(value, 1.0f/2.4f) - 0.055f;
}
void expect_color(EditorTheme::ColorToken token, unsigned rgb) {
    const auto value = EditorTheme::color(token);
    const auto match = [rgb](float channel, int shift) {
        return std::abs(encode(channel) * 255.0f - static_cast<float>((rgb >> shift) & 255)) < 0.01f;
    };
    check(value.w == 1 && match(value.x, 16) && match(value.y, 8) && match(value.z, 0),
        "sRGB design value must survive swapchain encoding");
}
void acknowledge_textures() {
    for (auto* texture : ImGui::GetPlatformIO().Textures) {
        if (texture->Status == ImTextureStatus_WantCreate) texture->SetTexID(1);
        if (texture->Status == ImTextureStatus_WantCreate || texture->Status == ImTextureStatus_WantUpdates)
            texture->SetStatus(ImTextureStatus_OK);
    }
}
}

int main() {
    using namespace sentwin::editor::scene_view;
    check(inspector_fraction > .28f && inspector_fraction < .30f, "Captured Inspector proportion");
    check(project_fraction > .53f && project_fraction < .55f, "Captured Project proportion");
    check(hierarchy_fraction > .36f && hierarchy_fraction < .38f, "Captured Hierarchy proportion");
    check(speed_multiplier(default_fly_speed) == 1.f, "Initial speed is 1x");
    check(adjusted_fly_speed(2.5f, 1) > 2.5f, "Wheel increases fly speed");
    check(adjusted_fly_speed(2.5f, -1) < 2.5f, "Wheel decreases fly speed");
    check(adjusted_fly_speed(80.f, 1000) == 80.f, "Upper speed clamp");
    check(adjusted_fly_speed(.1f, -1000) == .1f, "Lower speed clamp");
    check(adjusted_fly_speed(NAN, NAN) == default_fly_speed, "Invalid speed input is safe");
    using T = EditorTheme::ColorToken;
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ImGui::GetPlatformIO().Renderer_TextureMaxWidth = 4096;
    ImGui::GetPlatformIO().Renderer_TextureMaxHeight = 4096;
    io.Fonts->AddFontDefault();
    expect_color(T::Background, 0x141518);
    expect_color(T::Surface, 0x1e2024);
    expect_color(T::Toolbar, 0x1e2024);
    expect_color(T::Raised, 0x282b30);
    expect_color(T::Hover, 0x32363d);
    expect_color(T::Control, 0x16181b);
    expect_color(T::TabBar, 0x141518);
    expect_color(T::Border, 0x2b2f36);
    expect_color(T::Accent, 0x3a6ea5);
    expect_color(T::AccentHover, 0x4882bf);
    expect_color(T::Text, 0xe2e5e9);
    expect_color(T::TextMuted, 0x8a919e);
    expect_color(T::OverlayBorder, 0x383d47);
    expect_color(T::AxisX, 0xa63a3a);
    expect_color(T::AxisY, 0x3a8e54);
    expect_color(T::AxisZ, 0x3a6ea5);
    for (int index = 0; index < static_cast<int>(T::Count); ++index) {
        const auto value = EditorTheme::color(static_cast<T>(index));
        check(std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) &&
            value.x >= 0 && value.x <= 1 && value.y >= 0 && value.y <= 1 &&
            value.z >= 0 && value.z <= 1 && value.w >= 0 && value.w <= 1, "Invalid theme token");
    }
    for (float dpi : {1.0f, 1.25f, 1.5f, 2.0f}) {
        EditorTheme::apply(dpi);
        auto& s = ImGui::GetStyle();
        check(equal(s.Colors[ImGuiCol_WindowBg], EditorTheme::color(T::Surface)) &&
              equal(s.Colors[ImGuiCol_ChildBg], s.Colors[ImGuiCol_WindowBg]), "Nested panels must not change surface level");
        check(equal(s.Colors[ImGuiCol_DockingEmptyBg], EditorTheme::color(T::Background)), "Docking base must remain darkest");
        check(equal(s.Colors[ImGuiCol_MenuBarBg], EditorTheme::color(T::Toolbar)), "Toolbar mapping");
        check(equal(s.Colors[ImGuiCol_Tab], EditorTheme::color(T::Background)) &&
              equal(s.Colors[ImGuiCol_TitleBgActive], s.Colors[ImGuiCol_Tab]) &&
              equal(s.Colors[ImGuiCol_TabSelected], EditorTheme::color(T::Raised)) &&
              equal(s.Colors[ImGuiCol_TabDimmedSelected], s.Colors[ImGuiCol_TabSelected]), "Title and tab surface mapping");
        check(equal(s.Colors[ImGuiCol_FrameBg], EditorTheme::color(T::Control)), "Recessed input mapping");
        check(!equal(s.Colors[ImGuiCol_Button], s.Colors[ImGuiCol_ButtonHovered]) &&
              !equal(s.Colors[ImGuiCol_ButtonHovered], s.Colors[ImGuiCol_ButtonActive]), "Normal, hover and pressed must differ");
        check(!equal(s.Colors[ImGuiCol_Header], s.Colors[ImGuiCol_HeaderHovered]) && s.DisabledAlpha < 1,
            "Selection, hover and disabled must remain distinct");
        const auto project = EditorTheme::project_style();
        const auto list=EditorTheme::project_grid_layout(500*dpi,1000,16*dpi,16);
        const auto small=EditorTheme::project_grid_layout(500*dpi,1000,16*dpi,48);
        const auto large=EditorTheme::project_grid_layout(500*dpi,1000,16*dpi,128);
        check(list.columns==1&&list.cell_width==500*dpi&&list.rows==1000,"Compact list geometry/DPI");
        check(small.columns>=large.columns&&small.thumbnail_size==48*dpi&&large.thumbnail_size==128*dpi,
            "Thumbnail slider must change real layout dimensions at every DPI");
        check(list.visible_range(500,300*dpi).end_item-list.visible_range(500,300*dpi).first_item<30,
            "Compact list must retain visible-item clipping");
        check(equal(project.accent, EditorTheme::color(T::Accent)) &&
              equal(project.selection, s.Colors[ImGuiCol_Header]), "No separate Project selection palette");
        check(s.WindowBorderSize == 0 && s.ChildBorderSize == 0 &&
              s.FrameBorderSize == dpi && s.DockingSeparatorSize == dpi,
            "Borderless panels and one-logical-pixel field outlines and gutters");
        EditorTheme::apply(dpi);
        check(s.WindowPadding.x == 10*dpi && s.WindowPadding.y == 8*dpi &&
              s.FramePadding.x == 8*dpi && s.FramePadding.y == 5*dpi &&
              s.ItemSpacing.x == 8*dpi && s.ItemSpacing.y == 6*dpi &&
              s.ItemInnerSpacing.x == 6*dpi && s.ItemInnerSpacing.y == 4*dpi,
            "DPI-scaled spacing is idempotent");
        check(s.WindowRounding == 2*dpi && s.ChildRounding == 2*dpi &&
              s.FrameRounding == 4*dpi && s.PopupRounding == 4*dpi && s.TabRounding == 3*dpi &&
              EditorTheme::metrics().scene_overlay_rounding == 6*dpi,
            "DPI-scaled corner radii");
        io.DisplaySize = {1024*dpi, 768*dpi}; io.DeltaTime = 1.0f/60.0f;
        for (int frame = 0; frame < 3; ++frame) {
            acknowledge_textures();
            ImGui::NewFrame();
            ImGui::SetNextWindowPos({10*dpi,10*dpi});
            ImGui::SetNextWindowSize({600*dpi,400*dpi});
            ImGui::Begin("Theme surfaces", nullptr, ImGuiWindowFlags_MenuBar);
            if (ImGui::BeginMenuBar()) {
                if (ImGui::BeginMenu("File")) { ImGui::MenuItem("Open"); ImGui::EndMenu(); }
                ImGui::EndMenuBar();
            }
            if (ImGui::BeginTabBar("Panels")) {
                if (ImGui::BeginTabItem("Inspector")) {
                    ImGui::BeginChild("Properties", {0,120*dpi}, ImGuiChildFlags_Borders);
                    {
                        const EditorTheme::InspectorRows rows;
                        char text[32] = "Object";
                        const auto name_id=ImGui::GetID("##ObjectName");
                        ImGui::InputText(rows.field("Name", "##ObjectName").c_str(), text, sizeof(text));
                        const auto name_min=ImGui::GetItemRectMin();
                        const auto name_max=ImGui::GetItemRectMax();
                        check(ImGui::GetItemID()==name_id, "Property row preserves the edited widget ID");
                        float bias=0.5f;
                        ImGui::DragFloat(rows.field("Shadow Normal Bias").c_str(), &bias);
                        const auto bias_min=ImGui::GetItemRectMin();
                        const auto bias_max=ImGui::GetItemRectMax();
                        check(name_min.x==bias_min.x && name_max.x==bias_max.x && bias_min.y>name_max.y,
                            "Inspector widgets share a value column and vertical gap");
                        const float field_height = std::max(22*dpi, ImGui::GetFontSize() + 10*dpi);
                        check(name_max.y-name_min.y==field_height && bias_max.y-bias_min.y==field_height,
                            "Inspector controls scale to the theme height");
                    }
                    check(s.FramePadding.y==5*dpi && s.ItemSpacing.x==8*dpi,
                        "Inspector row style restores shared ImGui metrics");
                    ImGui::Button("Normal"); ImGui::SameLine();
                    ImGui::BeginDisabled(); ImGui::Button("Disabled"); ImGui::EndDisabled();
                    ImGui::Selectable("Selected object", true);
                    const auto selected_color = ImGui::GetStyleColorVec4(ImGuiCol_Header);
                    EditorTheme::section_header("Transform", ImGuiTreeNodeFlags_DefaultOpen);
                    check(equal(selected_color, ImGui::GetStyleColorVec4(ImGuiCol_Header)),
                        "Neutral component header must restore object-selection colors");
                    ImGui::EndChild(); ImGui::EndTabItem();
                }
                ImGui::EndTabBar();
            }
            ImGui::End(); ImGui::Render();
            acknowledge_textures();
            if (frame > 0) check(ImGui::GetDrawData()->TotalVtxCount > 0, "Headless surface rendering produced no geometry");
        }
    }
    check(EditorTheme::sanitize_dpi_scale(std::numeric_limits<float>::quiet_NaN()) == 1,
        "Invalid DPI must be safe");
    ImGui::DestroyContext();
    return 0;
}
