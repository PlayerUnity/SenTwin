#include "editor/AssetGridLayout.h"
#include "editor/AssetCell.h"
#include "editor/AssetCellPreview.h"
#include "editor/EditorTheme.h"
#include "editor/EditorI18n.h"
#include "editor/ProjectDirectoryDisplayList.h"
#include "editor/ProjectFolderOperations.h"
#include <imgui_internal.h>
#include <chrono>
#include <iostream>
#include <limits>

int main() {
    int failures = 0;
    const auto check = [&](bool value, const char* message) {
        if (!value) { ++failures; std::cerr << message << '\n'; }
    };
    using namespace sentwin::editor;
    {
        const auto folder_test = std::filesystem::temp_directory_path()/
            ("project-folder-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        const auto assets = folder_test/"Assets";
        std::filesystem::create_directories(assets);
        std::filesystem::create_directories(folder_test/"Assets-other");
        std::string error;
        const auto created=create_project_folder(assets,assets,"中文 文件夹",error);
        check(!created.empty() && std::filesystem::is_directory(created),"Chinese folder creation failed");
        check(create_project_folder(assets,assets,"中文 文件夹",error).empty(),"Duplicate folder was overwritten");
        check(create_project_folder(assets,folder_test/"Assets-other","Outside",error).empty(),
            "Folder creation accepted an outside target with the same prefix");
        for (const auto* name : {"", "..", "a/b", "a\\b", "CON", "LPT1.txt", "trailing.", "trailing "})
            check(!valid_project_folder_name(name),"Invalid Windows folder name accepted");
        std::filesystem::remove_all(folder_test);
    }
    i18n::set_locale(i18n::Locale::ChineseSimplified);
    check(std::string_view(i18n::text("Project")) == "项目" &&
        std::string_view(i18n::window("Project")) == "项目###Project",
        "Chinese Project label lost stable docking identity");
    i18n::set_locale(i18n::Locale::English);
    check(std::string_view(i18n::text("Project")) == "Project" &&
        std::string_view(i18n::window("Project")) == "Project",
        "English locale fallback failed");
    i18n::set_locale(i18n::Locale::ChineseSimplified);
    using namespace sentwin::editor::preview;
    AssetPreviewRequest preview;
    preview.key.project_uuid="project"; preview.key.asset_uuid="asset";
    preview.key.preview_type=AssetPreviewType::Texture;
    preview.key.width=preview.key.height=128; preview.request_generation=1;
    preview.asset_type=sentwin::assets::AssetType::Texture;
    int queries=0;
    AssetPreviewState response=AssetPreviewState::Queued;
    const auto query=[&](AssetPreviewRequest r) {
        ++queries;
        check(r.priority==AssetPreviewPriority::ProjectVisible && !r.realtime,"Wrong cell preview priority or realtime request");
        AssetPreviewQueryResult result; result.state=response; return result;
    };
    check(!query_visible_asset_cell_preview(false,preview,query) && queries==0,"Invisible cell queried preview");
    auto unregistered=preview; unregistered.key.asset_uuid.clear();
    check(!query_visible_asset_cell_preview(true,unregistered,query) && queries==0,"Unregistered asset queried preview");
    for(const auto state : {AssetPreviewState::Queued,AssetPreviewState::ReadyForGpu,AssetPreviewState::Ready,AssetPreviewState::Failed}) {
        response=state;
        check(query_visible_asset_cell_preview(true,preview,query)->state==state,"Cell preview state lost");
    }
    check(queries==4,"Preview query count incorrect");
    AssetPreviewQueryResult badge_result;
    for (const auto pending : {AssetPreviewState::Queued, AssetPreviewState::Preparing,
             AssetPreviewState::ReadyForGpu, AssetPreviewState::Rendering, AssetPreviewState::Waiting}) {
        badge_result.state = pending;
        check(asset_cell_preview_badge(badge_result) == AssetCellBadge::Loading, "Pending preview must use the loading mark");
    }
    badge_result.state = AssetPreviewState::Failed;
    badge_result.error.type = AssetPreviewErrorType::DecodeFailed;
    check(asset_cell_preview_badge(badge_result) == AssetCellBadge::Failed, "Decode failure must use the failed mark");
    for (const auto missing : {AssetPreviewErrorType::AssetMissing, AssetPreviewErrorType::ArtifactMissing}) {
        badge_result.error.type = missing;
        check(asset_cell_preview_badge(badge_result) == AssetCellBadge::Missing, "Missing resource must have its own mark");
    }
    badge_result.error.type = AssetPreviewErrorType::None;
    for (const auto unmarked : {AssetPreviewState::NotRequested, AssetPreviewState::Ready, AssetPreviewState::Stale, AssetPreviewState::Cancelled}) {
        badge_result.state = unmarked;
        check(asset_cell_preview_badge(badge_result) == AssetCellBadge::None, "Normal and inactive previews must be unmarked");
    }
    check(asset_cell_preview_extent(96)==128 && asset_cell_preview_extent(160)==256 &&
        asset_cell_preview_extent(999)==512,"Preview size classes incorrect");
    check(asset_cell_image_fit(200,100,64) == std::pair<float,float>{64,32}, "Image aspect ratio changed");
    check(asset_cell_image_fit(0,100,64) == std::pair<float,float>{0,0}, "Invalid image dimensions unsafe");
    const std::string chinese = "\xe4\xb8\xad\xe6\x96\x87\xe5\x90\x8d";
    check(asset_cell_ellipsize(chinese,6.f,[](const std::string& s){return float(s.size());}) == chinese.substr(0,3)+"...", "UTF8 ellipsis split a character");
    auto layout = AssetGridLayout::calculate({157, 7, 64, 5, 5, 10, 10, 28});
    check(layout.columns == 1, "Below two-cell threshold must be one column");
    layout = AssetGridLayout::calculate({158, 7, 64, 5, 5, 10, 10, 28});
    check(layout.columns == 2 && layout.rows == 4 && layout.cell_width == 74 && layout.cell_height == 102,
        "Cell/row/column calculation failed");
    check(layout.total_content_height == 438, "Trailing row gap included in height");
    const auto item = layout.position(3);
    check(item && item->row == 1 && item->column == 1 && item->x == 84 && item->y == 112 &&
        item->image_y == 117 && item->name_y == 181, "Item/image/name positions incorrect");
    check(!layout.position(7), "Out-of-range index accepted");
    const auto top = layout.visible_range(0, 102);
    check(top.first_item == 0 && top.end_item == 2, "Top visible range incorrect");
    const auto middle = layout.visible_range(112, 102);
    check(middle.first_item == 2 && middle.end_item == 4, "Middle visible range incorrect");
    const auto bottom = layout.visible_range(999999, 102);
    check(bottom.first_item == 6 && bottom.end_item == 7 && bottom.clamped_scroll == 336,
        "Partial last row or scroll clamp incorrect");
    check(AssetGridLayout::calculate({100, 0}).visible_range(500, 100).end_item == 0,
        "Empty visible range incorrect");
    for (const double width : {74.0, 158.0, 600.0}) {
        const auto resized = AssetGridLayout::calculate({width, 7});
        const auto range = resized.visible_range(999999, 150);
        check(range.first_item <= range.end_item && range.end_item <= 7,
            "Resize yielded invalid indices");
    }
    for (const double width : {0.0, -50.0, 1.0, 73.0})
        check(AssetGridLayout::calculate({width, 10}).columns == 1, "Narrow layout lost its only column");
    const auto empty = AssetGridLayout::calculate({500, 0});
    check(empty.rows == 0 && empty.total_content_height == 0 && !empty.position(0), "Empty grid incorrect");
    const auto large = AssetGridLayout::calculate({800, 10000000});
    check(large.position(9999999) && std::isfinite(large.total_content_height), "Large grid failed");
    const auto maximum = AssetGridLayout::calculate({1, std::numeric_limits<std::size_t>::max()});
    check(maximum.rows == maximum.item_count && std::isfinite(maximum.total_content_height), "Row count overflow");
    const auto invalid = AssetGridLayout::calculate({std::numeric_limits<double>::quiet_NaN(), 2,
        std::numeric_limits<double>::infinity(), -1, -1, -1, -1, -1});
    check(invalid.columns == 1 && invalid.cell_width > 0 && std::isfinite(invalid.total_content_height), "Invalid dimensions unsafe");
    const auto huge = AssetGridLayout::calculate({std::numeric_limits<double>::max(), 2,
        std::numeric_limits<double>::max(), std::numeric_limits<double>::max()});
    check(std::isfinite(huge.total_content_height), "Extreme finite dimensions overflowed");
    ImGui::CreateContext();
    for (const float dpi : {1.f, 1.25f, 1.5f, 2.f}) {
        EditorTheme::apply(dpi);
        const auto project = EditorTheme::project_style();
        const auto reference = EditorTheme::project_grid_layout(300 * dpi, 10, 15 * dpi);
        check(reference.columns == 4 && reference.rows == 3 && reference.cell_height == 79 * dpi &&
            reference.column_stride == 75 * dpi, "Reference grid must distribute column width");
        check(EditorTheme::project_grid_layout(20 * dpi, 1, 15 * dpi).columns == 1,
            "Narrow reference grid must retain one column");
        check(project.tree_width == 200 * dpi && project.thumbnail_size == 64 * dpi &&
            project.grid_padding.x == 12 * dpi && project.grid_padding.y == 8 * dpi,
            "Project reference dimensions must scale with DPI");
        check(EditorTheme::color(EditorTheme::ColorToken::Accent).z == project.accent.z &&
            project.accent.z > project.accent.x,
            "Project and other panels must share the same blue accent");
        const auto scaled = AssetGridLayout::calculate(EditorTheme::asset_grid_layout_input(158 * dpi, 7));
        check(scaled.columns == 2 && scaled.rows == 4 && scaled.cell_width == 74 * dpi &&
            scaled.cell_height == 102 * dpi && scaled.total_content_height == 438 * dpi, "Theme/DPI scaling inconsistent");
    }
    {
        auto& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(512,512);
        io.DeltaTime = 1.f/60.f;
        unsigned char* pixels = nullptr;
        int width=0, height=0;
        io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);
        ImGui::NewFrame();
        auto* icons = ImGui::GetBackgroundDrawList();
        for (const float dpi : {1.f,1.25f,1.5f,2.f}) {
            for (const auto icon : {sentwin::core::EditorAssetIcon::Folder,
                    sentwin::core::EditorAssetIcon::File,sentwin::core::EditorAssetIcon::Texture,
                    sentwin::core::EditorAssetIcon::Material,sentwin::core::EditorAssetIcon::Model}) {
                const auto before = icons->VtxBuffer.Size;
                const float box = 64.f*dpi;
                draw_project_asset_icon(*icons,ImVec2(10,10),box,icon);
                check(icons->VtxBuffer.Size>before,"Asset icon did not emit geometry");
                for (int i=before;i<icons->VtxBuffer.Size;++i) {
                    const auto p=icons->VtxBuffer[i].pos;
                    check(std::isfinite(p.x) && std::isfinite(p.y) && p.x>=9 && p.y>=9 &&
                        p.x<=11+box && p.y<=11+box,"Asset icon escaped its DPI-scaled cell");
                }
            }
        }
        const auto before=icons->VtxBuffer.Size;
        draw_project_asset_icon(*icons,ImVec2(0,0),0,sentwin::core::EditorAssetIcon::Folder);
        draw_project_asset_icon(*icons,ImVec2(0,0),std::numeric_limits<float>::quiet_NaN(),
            sentwin::core::EditorAssetIcon::Folder);
        check(icons->VtxBuffer.Size==before,"Invalid icon size emitted geometry");
        ImGui::EndFrame();
    }
    ImGui::DestroyContext();
    for (const bool list : {false, true}) {
        ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.DisplaySize = {512, 480};
        io.DeltaTime = 1.0f / 60.0f;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        auto& platform = ImGui::GetPlatformIO();
        platform.Renderer_TextureMaxWidth = platform.Renderer_TextureMaxHeight = 4096;
        io.Fonts->AddFontDefault();
        EditorTheme::apply(1);
        ImGui::GetStyle().HoverDelayShort = 0;
        ImGui::GetStyle().HoverDelayNormal = 0;
        ImGui::GetStyle().HoverStationaryDelay = 0;

        AssetCellInput cell;
        cell.list_view = list;
        cell.selected = true;
        cell.icon = sentwin::core::EditorAssetIcon::Folder;
        cell.name = "A long Project item name that is wider than the space reserved for the caption.txt";
        cell.display_name = cell.name.substr(0, cell.name.size() - 4);
        ImGuiID id{};
        ImRect item;
        ImVec2 click_point;
        bool selected_fill = false, hover_fill = false, focused = false, focus_outline = false, request_focus = false;
        bool hovered = false, clicked = false;
        std::string log;
        const auto draw = [&] {
            ImGui::NewFrame();
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({335, 210});
            ImGui::Begin("Project cell fixture", nullptr, ImGuiWindowFlags_NoSavedSettings);
            const auto origin = ImGui::GetCursorScreenPos();
            const auto bounds = EditorTheme::project_grid_layout(320, 1, ImGui::GetTextLineHeight(), list ? 20.0f : 64.0f);
            click_point = {origin.x + float(bounds.cell_width) * 0.84f,
                origin.y + (list ? float(bounds.cell_height) * 0.5f
                                 : float(bounds.thumbnail_size + bounds.name_height * 0.5))};
            if (request_focus) { ImGui::SetKeyboardFocusHere(); request_focus = false; }
            auto* draw_list = ImGui::GetWindowDrawList();
            const int first_vertex = draw_list->VtxBuffer.Size;
            ImGui::LogToBuffer();
            clicked = draw_asset_cell(cell, bounds);
            id = ImGui::GetItemID();
            item = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
            hovered = ImGui::IsItemHovered();
            focused = ImGui::IsItemFocused();
            log = GImGui->LogBuffer.c_str();
            ImGui::LogFinish();
            const auto style = EditorTheme::project_style();
            const auto outside_thumbnail = [&](const ImDrawVert& vertex) {
                return vertex.pos.x > origin.x + float(bounds.cell_width) * 0.75f &&
                    (list || vertex.pos.y > origin.y + float(bounds.thumbnail_size));
            };
            const auto painted = [&](ImVec4 color) {
                const auto ink = ImGui::GetColorU32(color);
                for (int i = first_vertex; i < draw_list->VtxBuffer.Size; ++i) {
                    const auto& vertex = draw_list->VtxBuffer[i];
                    if (vertex.col == ink && outside_thumbnail(vertex)) return true;
                }
                return false;
            };
            selected_fill = painted(style.selection);
            hover_fill = painted(style.hover_tint);
            focus_outline = painted(style.accent);
            ImGui::End();
            ImGui::Render();
        };
        draw();
        const auto initial_id = id;
        const auto initial_item = item;
        check(selected_fill, "Selection must cover the caption area as well as the thumbnail");
        cell.icon = sentwin::core::EditorAssetIcon::Model;
        cell.badge = AssetCellBadge::Loading;
        draw();
        check(id == initial_id && item.Min.x == initial_item.Min.x && item.Min.y == initial_item.Min.y &&
            item.Max.x == initial_item.Max.x && item.Max.y == initial_item.Max.y && selected_fill,
            "Changing asset type or preview state must preserve cell geometry and interaction ID");
        request_focus = true;
        draw(); draw();
        check(focused && focus_outline, "Keyboard focus must outline the complete cell");
        io.AddMousePosEvent(click_point.x, click_point.y);
        draw(); draw();
        check(hovered && hover_fill && id == initial_id, "Hover feedback and tooltip must preserve the full-cell Selectable");
        check(log.find(cell.name) != std::string::npos, "Hover tooltip must show the full long filename");
        io.AddMouseButtonEvent(0, true);
        draw();
        const bool clicked_on_press = clicked;
        io.AddMouseButtonEvent(0, false);
        draw();
        check(clicked_on_press || clicked, "Caption side of the cell must remain selectable");
        ImGui::DestroyContext();
    }
    ProjectDirectoryCache cache;
    ProjectDirectoryDisplayList display;
    display.query(cache, "Assets", "Assets", "");
    for (const double width : {100.0, 300.0, 800.0}) {
        AssetGridLayout::calculate({width, 0});
        display.query(cache, "Assets", "Assets", "");
    }
    check(display.rebuild_count == 1 && display.cache_hit_count == 3, "Resize rebuilt directory data");
    return failures ? 1 : 0;
}
