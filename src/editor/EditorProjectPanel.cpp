#include "EditorProjectPanel.h"
#include "ModelAssetDropRegistry.h"
#include "HierarchyObjectDrag.h"
#include "../core/ProjectSettingsService.h"
#include "EditorTheme.h"
#include "EditorI18n.h"
#include "AssetCell.h"
#include "AssetCellPreview.h"
#include "../core/EditorAssetIcons.h"
#include "ProjectPanelLayout.h"
#include "preview/TexturePreviewProvider.h"
#include "PrefabCreationProjectUpdater.h"
#include "InputActionAssetCreationService.h"
#include "ProjectFolderOperations.h"
#include "ScriptCreationModel.h"
#include "ScriptPlayGate.h"

#include "../assets/AssetUuid.h"
#include "../assets/AssetManager.h"
#include "../assets/MaterialAssetSerializer.h"
#include "../assets/import/ModelAssetDeletionService.h"
#include "../assets/import/ModelImportService.h"
#include "../assets/import/ModelSourceMeta.h"
#include "../assets/import/ModelTextureDependency.h"
#include "../assets/artifact/PersistentArtifactRegistry.h"
#include "../core/Log.h"
#include "../core/Utf8Path.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <fstream>
#include <limits>
#include <system_error>
#include <utility>
#include <vector>
#include <set>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#endif

namespace {

std::string sanitized_asset_filename(std::string name) {
    constexpr std::string_view invalid_characters = "<>:\"/\\|?*";
    for (char& character : name) {
        if (invalid_characters.find(character) != std::string_view::npos ||
            static_cast<unsigned char>(character) < 32) {
            character = '_';
        }
    }
    while (!name.empty() && (name.back() == ' ' || name.back() == '.')) {
        name.pop_back();
    }
    const auto first = std::find_if_not(name.begin(), name.end(), [](unsigned char character) {
        return std::isspace(character) != 0;
    });
    name.erase(name.begin(), first);
    return name;
}

bool path_is_inside_root(
    const std::filesystem::path& root,
    const std::filesystem::path& candidate) {
    std::error_code error;
    std::filesystem::path normalized_root = std::filesystem::weakly_canonical(root, error);
    if (error) return false;
    std::filesystem::path normalized_candidate =
        std::filesystem::weakly_canonical(candidate, error);
    if (error) return false;

    auto root_component = normalized_root.begin();
    auto candidate_component = normalized_candidate.begin();
    for (; root_component != normalized_root.end();
         ++root_component, ++candidate_component) {
        if (candidate_component == normalized_candidate.end()) return false;
#ifdef _WIN32
        std::string left = root_component->string();
        std::string right = candidate_component->string();
        std::transform(left.begin(), left.end(), left.begin(), [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
        std::transform(right.begin(), right.end(), right.begin(), [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
        if (left != right) return false;
#else
        if (*root_component != *candidate_component) return false;
#endif
    }
    return true;
}

bool is_model_source(const std::filesystem::path& path) {
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
    return extension == ".fbx" || extension == ".obj" ||
        extension == ".gltf" || extension == ".glb";
}

std::string event_result_key(const std::filesystem::path& path) {
    std::string result = path.lexically_normal().generic_string();
#ifdef _WIN32
    std::transform(
        result.begin(), result.end(), result.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
#endif
    return result;
}

std::optional<std::filesystem::path> choose_model_source_file() {
#ifdef _WIN32
    std::array<wchar_t, 32768> path_buffer{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFile = path_buffer.data();
    dialog.nMaxFile = static_cast<DWORD>(path_buffer.size());
    dialog.lpstrFilter =
        L"Model Files (*.fbx;*.obj;*.gltf;*.glb)\0"
        L"*.fbx;*.obj;*.gltf;*.glb\0"
        L"All Files (*.*)\0*.*\0";
    dialog.nFilterIndex = 1;
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST |
        OFN_NOCHANGEDIR | OFN_EXPLORER;
    if (GetOpenFileNameW(&dialog) == TRUE) {
        return std::filesystem::path(path_buffer.data());
    }
#endif
    return std::nullopt;
}

} // namespace

void EditorProjectPanel::set_asset_manager(AssetManager* asset_manager) {
    asset_manager_ = asset_manager;
    if (!asset_manager_ || script_compilation_service_->
            script_compilation_snapshot().available)
        return;
    if (std::ranges::any_of(
            asset_manager_->asset_registry().entries(), [](const auto& entry) {
                return entry.type == nexus::assets::AssetType::CSharpScript &&
                    !entry.missing;
            })) {
        script_compilation_service_->request_compile();
    }
}

void EditorProjectPanel::set_asset_preview_bridge(
    AssetPreviewQuery query,
    AssetPreviewTextureResolver texture_resolver,
    std::uint64_t project_lifecycle_operation_token, AssetPreviewQuery cached_query) {
    asset_preview_query_ = std::move(query);
    asset_preview_cached_query_ = std::move(cached_query);
    asset_preview_texture_resolver_ = std::move(texture_resolver);
    preview_project_lifecycle_token_ = project_lifecycle_operation_token;
}

void EditorProjectPanel::set_project_context(
    const nexus::core::ProjectContext& context) {
    ++model_drag_generation_;
    if (file_operation_cancel_) file_operation_cancel_->store(true);
    ++project_file_generation_;
    create_script_requested_ = false; create_script_directory_.clear();
    context_item_path_.clear(); folder_rename_path_.clear(); cut_asset_path_.clear(); context_popup_requested_ = false;
    external_file_drops_.clear(); pending_external_imports_.clear();
    create_folder_parent_.clear(); pending_folder_create_ = false;
    asset_event_queue_.clear();
    pending_prefab_creation_commits_.clear();
    completed_prefab_creations_.clear();
    project_context_ = context;
    project_closing_ = false;
    closing_script_task_.reset();
    root_path_ = context.assets_root;
    state_.reset(context.project_uuid, root_path_);
    search_buffer_.fill(0); batch_delete_candidates_.clear(); batch_delete_queue_.clear();
    missing_selected_asset_path_.clear();
    asset_interactions_.reset();
    texture_chain_trace_signatures_.clear();
    rename_candidate_path_.clear(); pending_rename_source_.clear(); pending_rename_destination_.clear();
    delete_candidate_path_.clear(); pending_move_source_.clear(); pending_move_directory_.clear();
    display_list_.reset();
    asset_grid_layout_ = {};
    selected_asset_identities_by_path_.clear();
    directory_tree_width_ = 200.f;
    selected_asset_path_.clear();
    selected_material_.reset();
    const auto project_settings =
        nexus::core::ProjectSettingsService::load(context).settings;
    import_settings_.preserve_node_hierarchy =
        project_settings.import_defaults.preserve_node_hierarchy;
    import_settings_.generate_missing_normals =
        project_settings.import_defaults.generate_missing_normals;
    import_settings_.generate_missing_tangents =
        project_settings.import_defaults.generate_missing_tangents;
    import_settings_.import_materials =
        project_settings.import_defaults.import_materials;
    import_settings_.import_textures =
        project_settings.import_defaults.import_textures;
    import_settings_.use_vertex_colors = project_settings.import_defaults.use_vertex_colors;
    import_settings_.generate_mesh_chunks =
        project_settings.import_defaults.generate_mesh_chunks;
    import_settings_.max_triangles_per_chunk =
        project_settings.import_defaults.max_triangles_per_chunk;
    import_settings_.generate_lods =
        project_settings.import_defaults.generate_lods;
    import_settings_.lod_count =
        project_settings.import_defaults.lod_count;
    if (initialized_) directory_cache_.set_root(root_path_);
    else directory_cache_.request_full_rebuild();
}

void EditorProjectPanel::set_script_compilation_context(
    const nexus::core::EditorRuntimeContext& editor_context,
    std::uint64_t project_generation) {
    script_compilation_service_->configure(
        editor_context, project_context_, project_generation,
        [this](const nexus::editor::ScriptCompileResult& result,
               std::string* error) {
            return asset_manager_ &&
                asset_manager_->apply_script_compilation_completed(
                    result.project_uuid, result.compile_generation,
                    result.assembly_path, error);
        });
    if (asset_manager_ && std::ranges::any_of(
            asset_manager_->asset_registry().entries(), [](const auto& entry) {
                return entry.type == nexus::assets::AssetType::CSharpScript &&
                    !entry.missing;
            })) {
        script_compilation_service_->request_compile();
    }
}

void EditorProjectPanel::detach_script_compilation_service_after_close(
    bool success, std::string diagnostic) {
    nexus::editor::EditorTaskViewModel task;
    // EditorProjectLifecycle may already have destroyed the project-owned
    // service. begin_project_close() captured its last task view beforehand.
    if (closing_script_task_)
        task = std::move(*closing_script_task_);
    else {
        task.task_id = "project:script-compilation";
        task.task_type = nexus::editor::EditorTaskType::ScriptCompilation;
        task.display_name = "Project C# Scripts (closing)";
    }
    task.state = success ? nexus::editor::EditorTaskState::Cancelled
                         : nexus::editor::EditorTaskState::Failed;
    task.progress = 1.0f;
    task.error = std::move(diagnostic);
    task.can_cancel = false;
    closing_script_task_ = std::move(task);
    script_compilation_service_ = &owned_script_compilation_service_;
}

void EditorProjectPanel::begin_project_close() {
    batch_delete_candidates_.clear(); batch_delete_queue_.clear();
    script_source_monitor_.close(); script_play_check_started_ = false;
    if (file_operation_cancel_) file_operation_cancel_->store(true);
    ++project_file_generation_;
    context_item_path_.clear(); folder_rename_path_.clear(); cut_asset_path_.clear(); context_popup_requested_ = false;
    if (project_closing_) return;
    project_closing_ = true;
    external_file_drops_.clear(); pending_external_imports_.clear();
    create_folder_parent_.clear(); pending_folder_create_ = false;
    for (auto& [path, result] : pending_prefab_creation_commits_) {
        result.status = nexus::assets::PrefabCreationStatus::PartialSuccess;
        result.user_error =
            "Prefab 已保存，但项目正在关闭，资产注册尚未提交。";
        result.diagnostic =
            "Reopen the project and use Refresh/Rebuild Registry to register the saved Prefab";
        completed_prefab_creations_.push_back(std::move(result));
    }
    pending_prefab_creation_commits_.clear();
    rename_candidate_path_.clear(); pending_rename_source_.clear(); pending_rename_destination_.clear();
    delete_candidate_path_.clear(); pending_move_source_.clear(); pending_move_directory_.clear();
    if (model_import_job_.busy()) model_import_job_.request_cancel();
    script_compilation_service_->begin_project_close();
    closing_script_task_ = script_compilation_service_->task_view();
}

void EditorProjectPanel::request_registry_rebuild() {
    if (project_closing_) return;
    rebuild_registries();
}

bool EditorProjectPanel::clean_project_cache(
    uint64_t* removed_bytes,
    size_t* removed_entries,
    std::string* result_error) {
    if (removed_bytes) *removed_bytes = 0;
    if (removed_entries) *removed_entries = 0;
    if (project_closing_) {
        if (result_error) *result_error = "Project is closing";
        return false;
    }

    uint64_t bytes = 0;
    size_t entries = 0;
    std::error_code error;
    const std::filesystem::path temp_root = project_context_.temp_root;
    if (!temp_root.empty() && std::filesystem::is_directory(temp_root, error)) {
        for (const auto& entry :
             std::filesystem::directory_iterator(temp_root, error)) {
            if (error) break;
            if (entry.is_regular_file(error))
                bytes += entry.file_size(error);
            entries += static_cast<size_t>(
                std::filesystem::remove_all(entry.path(), error));
            if (error) break;
        }
    }
    if (error) {
        if (result_error)
            *result_error = "Cannot clean project Temp: " + error.message();
        return false;
    }

    nexus::assets::PersistentArtifactRegistry registry;
    const std::filesystem::path registry_path =
        project_context_.artifact_registry_path();
    std::string registry_error;
    if (!std::filesystem::exists(registry_path)) {
        if (result_error)
            *result_error = "Artifact Registry is unavailable; rebuild it first";
        return false;
    }
    if (!registry.load(registry_path, &registry_error) ||
        !registry.repair_from_disk(
            root_path_, project_context_.artifact_root(), &registry_error)) {
        if (result_error) *result_error = registry_error;
        return false;
    }
    std::vector<std::filesystem::path> removed_paths;
    const size_t artifacts = registry.clean_unused(
        project_context_.artifact_root(), &removed_paths);
    for (const auto& path : removed_paths) {
        std::error_code size_error;
        if (std::filesystem::is_regular_file(path, size_error))
            bytes += std::filesystem::file_size(path, size_error);
    }
    if (!registry.save(registry_path, &registry_error)) {
        if (result_error) *result_error = registry_error;
        return false;
    }
    entries += artifacts;
    if (asset_manager_) asset_manager_->reload_material_assets();
    directory_cache_.request_full_rebuild();
    if (removed_bytes) *removed_bytes = bytes;
    if (removed_entries) *removed_entries = entries;
    NEXUS_INFO(
        "Project cache cleaned: entries={}, bytes={}, Temp='{}', "
        "unusedArtifacts={}",
        entries, bytes, temp_root.string(), artifacts);
    return true;
}

std::filesystem::path EditorProjectPanel::session_directory() const {
    if (!state_.current_directory.empty()) return state_.current_directory;
    std::error_code error;
    if (!selected_asset_path_.empty() &&
        std::filesystem::is_directory(selected_asset_path_, error))
        return selected_asset_path_;
    if (!selected_asset_path_.empty()) return selected_asset_path_.parent_path();
    return root_path_;
}

void EditorProjectPanel::restore_session_directory(
    const std::filesystem::path& directory) {
    std::error_code error;
    if (!directory.empty() && path_is_inside_root(root_path_, directory) &&
        std::filesystem::is_directory(directory, error) && !error)
        state_.navigate(directory);
}

bool EditorProjectPanel::draw() {
    ensure_assets_directory();
    bool refreshed = false;
    refreshed |= poll_file_operation();
    directory_cache_.update();

    ImGui::PushStyleColor(ImGuiCol_WindowBg, EditorTheme::project_style().background);
    const bool panel_visible = ImGui::Begin(nexus::editor::i18n::window("Project"));
    ImGui::PopStyleColor();
    asset_preview_ui_stats_ = {};
    ++preview_frame_;

    poll_model_import_job();
    poll_model_delete_job();
    if (!project_closing_ && !file_operation_busy() && !model_import_job_.busy() && !model_delete_job_.busy() &&
        !pending_external_imports_.empty()) {
        auto task = std::move(pending_external_imports_.front());
        pending_external_imports_.pop_front();
        import_model_asset_from_path(task.first,task.second);
    }
    if (process_asset_events()) refreshed = true;
    if (asset_manager_)
        script_compilation_service_->update(asset_manager_->asset_registry());
    const bool import_busy = model_import_job_.busy();
    const bool delete_busy = model_delete_job_.busy();
    advance_batch_delete();
    const bool project_busy = import_busy || delete_busy || project_closing_ || file_operation_busy() || !batch_delete_queue_.empty();
    if (file_operation_busy()) ImGui::TextDisabled("Project file operation in progress...");
    if (!panel_visible) {
        external_file_drops_.clear();
        rename_candidate_path_.clear(); rename_identity_.reset(); rename_focus_requested_ = false;
        ImGui::End(); return refreshed;
    }
    if (state_.current_directory.empty() || !path_is_inside_root(root_path_, state_.current_directory))
        state_.navigate(root_path_);
    const auto& project_style = EditorTheme::project_style();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, project_style.background);
    ImGui::PushStyleColor(ImGuiCol_Border, EditorTheme::color(EditorTheme::ColorToken::Border));
    ImGui::PushStyleColor(ImGuiCol_Header, project_style.selection);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, project_style.hover);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, project_style.selection);
    ImGui::PushStyleColor(ImGuiCol_Text, project_style.text);
    const auto relative_directory = state_.current_directory.lexically_relative(root_path_);
    const auto path_label = std::string(nexus::editor::i18n::text("Path: ")) + nexus::core::path_to_utf8(
        relative_directory == "." ? root_path_.filename() : relative_directory);
    const float search_width=std::min(EditorTheme::px(EditorTheme::metrics().search_width),
        std::max(EditorTheme::px(80),ImGui::GetContentRegionAvail().x*.45f));
    const float search_x=ImGui::GetCursorPosX()+ImGui::GetContentRegionAvail().x-search_width;
    const auto path_origin=ImGui::GetCursorScreenPos();
    const float path_width=std::max(1.f,search_x-ImGui::GetCursorPosX()-EditorTheme::px(8));
    auto* header_draw=ImGui::GetWindowDrawList();
    header_draw->PushClipRect(path_origin,ImVec2(path_origin.x+path_width,path_origin.y+ImGui::GetFrameHeight()),true);
    header_draw->AddText(ImVec2(path_origin.x,path_origin.y+ImGui::GetStyle().FramePadding.y),
        ImGui::GetColorU32(ImGuiCol_Text),path_label.c_str());
    header_draw->PopClipRect();
    ImGui::Dummy(ImVec2(path_width,ImGui::GetFrameHeight()));
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", path_label.c_str());
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(),search_x));
    ImGui::SetNextItemWidth(search_width);
    if(ImGui::InputTextWithHint("##ProjectSearch",nexus::editor::i18n::text("Search files..."),
        search_buffer_.data(),search_buffer_.size())) {
        state_.search_text=search_buffer_.data(); asset_interactions_.reset();
    }
    if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s",nexus::editor::i18n::text("Search names in the current folder"));
    draw_model_import_progress();
    draw_model_delete_progress();
    ImGui::Separator();
    const float available = ImGui::GetContentRegionAvail().x;
    const float tree_width = std::min(EditorTheme::px(directory_tree_width_),
        std::max(EditorTheme::px(48), available - EditorTheme::px(84)));
    const float body_height=std::max(1.f,ImGui::GetContentRegionAvail().y-
        EditorTheme::px(EditorTheme::metrics().project_footer_height)-ImGui::GetStyle().ItemSpacing.y);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, project_style.tree_frame_padding);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, project_style.tree_item_spacing);
    ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, project_style.tree_indent);
    ImGui::PushStyleColor(ImGuiCol_ChildBg,EditorTheme::color(EditorTheme::ColorToken::Raised));
    ImGui::BeginChild("ProjectFolders", ImVec2(tree_width, body_height), false);
    const auto root_name = nexus::core::path_to_utf8(root_path_.filename());
    ImGui::SetNextItemOpen(true, ImGuiCond_FirstUseEver);
    const bool root_open = ImGui::TreeNodeEx(root_name.c_str(),
        ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth |
        ImGuiTreeNodeFlags_FramePadding |
        (state_.current_directory == root_path_ ? ImGuiTreeNodeFlags_Selected : 0));
    if (ImGui::IsItemClicked()) state_.navigate(root_path_);
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup)) {
        context_item_path_ = root_path_; state_.navigate(root_path_); context_popup_requested_ = true;
    }
    if (!project_busy) accept_material_drop(root_path_);
    if (root_open) { draw_directory_tree(root_path_); ImGui::TreePop(); }
    const auto tree_blank = ImGui::GetContentRegionAvail();
    if (tree_blank.y > 0 && tree_blank.x > 0) {
        ImGui::InvisibleButton("##FolderTreeBlank", tree_blank);
        if (ImGui::IsItemClicked()) clear_selection();
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup)) {
            context_item_path_.clear(); state_.navigate(root_path_); context_popup_requested_ = true;
        }
        if (!project_busy) accept_material_drop(root_path_);
    }
    draw_context_menu();
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    ImGui::SameLine(0,0);
    ImGui::InvisibleButton("##ProjectSplitter",ImVec2(EditorTheme::px(EditorTheme::metrics().project_splitter_width),body_height));
    ImGui::GetWindowDrawList()->AddRectFilled(ImGui::GetItemRectMin(),ImGui::GetItemRectMax(),
        ImGui::GetColorU32(EditorTheme::color(ImGui::IsItemHovered()||ImGui::IsItemActive()?
            EditorTheme::ColorToken::Accent:EditorTheme::ColorToken::Border)));
    if(ImGui::IsItemHovered()||ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if(ImGui::IsItemActive()) directory_tree_width_=std::clamp(directory_tree_width_+
        ImGui::GetIO().MouseDelta.x/EditorTheme::metrics().dpi_scale,80.f,
        std::max(80.f,(available-EditorTheme::px(100))/EditorTheme::metrics().dpi_scale));
    ImGui::SameLine(0,0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, project_style.grid_padding);
    ImGui::BeginChild("ProjectAssets", ImVec2(0, body_height), false);
    if (state_.current_directory != root_path_) {
        if (ImGui::Selectable("[..]", false))
            state_.navigate(state_.current_directory.parent_path());
        consume_external_file_drop({});
        reject_game_object_prefab_drop(
            "上一级导航项不是 Prefab 保存目录，请拖到文件夹或空白区域");
    }
    draw_asset_grid();
    if(ImGui::IsWindowHovered() && ImGui::GetIO().KeyCtrl && !ImGui::GetIO().WantTextInput &&
        !ImGui::IsAnyItemActive() && ImGui::GetIO().MouseWheel!=0 && !ImGui::IsPopupOpen("",ImGuiPopupFlags_AnyPopupId)) {
        ImGui::SetKeyOwner(ImGuiKey_MouseWheelY,ImGui::GetID("##ProjectThumbnailZoom"));
        state_.thumbnail_size=project_thumbnail_zoom(state_.thumbnail_size,ImGui::GetIO().MouseWheel);
    }
    if(!project_busy && ImGui::IsWindowFocused() && !ImGui::GetIO().WantTextInput &&
        !ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen("",ImGuiPopupFlags_AnyPopupId) &&
        ImGui::IsKeyPressed(ImGuiKey_Delete,false)) request_selection_delete();
    // Cover gaps between cells/unused columns too, without an input-stealing overlay.
    if (!project_busy) consume_external_file_drop(state_.current_directory,true);
    const ImVec2 grid_blank = ImGui::GetContentRegionAvail();
    if (grid_blank.x > 0.0f && grid_blank.y > 0.0f) {
        ImGui::InvisibleButton("##ProjectAssetGridBlank", grid_blank);
        if (ImGui::IsItemClicked()) clear_selection();
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup)) {
            context_item_path_.clear(); context_popup_requested_ = true;
        }
        if (!project_busy) accept_material_drop(state_.current_directory);
    }
    draw_context_menu();
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::Separator();
    const float footer_width=ImGui::GetContentRegionAvail().x;
    ImGui::TextDisabled("%zu / %zu",state_.selected_assets.size(),grid_total_asset_count_);
    const float slider_width=std::min(EditorTheme::px(150),footer_width*.45f);
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(),ImGui::GetWindowContentRegionMax().x-slider_width));
    ImGui::SetNextItemWidth(slider_width);
    int thumbnail=static_cast<int>(state_.thumbnail_size);
    if(ImGui::SliderInt("##ProjectThumbnailSize",&thumbnail,16,128,"")) state_.thumbnail_size=project_thumbnail_size(thumbnail);
    if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s: %u px (Ctrl + Wheel)",
        nexus::editor::i18n::text("Thumbnail size"),state_.thumbnail_size);
    ImGui::PopStyleColor(6);
    draw_delete_confirmation();
    draw_batch_delete_confirmation();
    draw_rename_popup();
    draw_create_script_popup();
    draw_create_folder_popup();
    if (!external_file_drops_.empty()) {
        NEXUS_WARN("外部文件拖入被拒绝：请拖到 Project 中的文件夹或资产网格空白区域（项目不能正在关闭或执行资产任务）");
        external_file_drops_.clear();
    }

    if (!project_busy && batch_delete_queue_.empty() && process_pending_file_operations()) {
        refreshed = true;
    }

    ImGui::End();
    if ((preview_frame_ % 120u) == 0u &&
        asset_preview_ui_stats_.visible_asset_count > 0) {
        NEXUS_TRACE(
            "AssetPreview UI VisibleAssetCount={} PreviewRequested={} "
            "PreviewCacheHit={} PreviewReady={} PreviewFailed={}",
            asset_preview_ui_stats_.visible_asset_count,
            asset_preview_ui_stats_.preview_requested,
            asset_preview_ui_stats_.preview_cache_hit,
            asset_preview_ui_stats_.preview_ready,
            asset_preview_ui_stats_.preview_failed);
    }
    if ((preview_frame_ % 120u) == 0u)
        NEXUS_TRACE("Project DirectoryListRebuildCount={} DirectoryListCacheHit={}",
            display_list_.rebuild_count, display_list_.cache_hit_count);
    if ((preview_frame_ % 120u) == 0u)
        NEXUS_TRACE("Project Grid TotalAssetCount={} VisibleCellCount={} GridBuildMs={:.3f}",
            grid_total_asset_count_, grid_visible_cell_count_, grid_build_ms_);
    return refreshed;
}

MaterialAsset* EditorProjectPanel::selected_material_asset() {
    return selected_material_ ? &*selected_material_ : nullptr;
}

const std::filesystem::path& EditorProjectPanel::selected_asset_path() const {
    if (asset_manager_ && state_.primary_asset &&
        state_.primary_asset->kind == ProjectAssetIdentity::Kind::AssetUuid) {
        const auto& uuid = state_.primary_asset->value;
        if (const auto relative = asset_manager_->asset_registry().relative_path_for_uuid(uuid))
            selected_asset_path_ = root_path_ / *relative;
        else if (const auto source = asset_manager_->reference_source_path(uuid))
            selected_asset_path_ = *source;
    }
    return selected_asset_path_;
}

std::optional<nexus::editor::preview::AssetPreviewRequest>
EditorProjectPanel::selected_asset_preview_request(
    std::uint32_t width,
    std::uint32_t height,
    std::uint64_t preview_settings_generation) const {
    if (selected_asset_path().empty()) return std::nullopt;
    auto request = build_asset_preview_request(
        selected_asset_path_, width, height, preview_settings_generation);
    if (request) {
        request->priority =
            nexus::editor::preview::AssetPreviewPriority::Inspector;
        request->realtime = request->key.preview_type ==
            nexus::editor::preview::AssetPreviewType::Model;
    }
    return request;
}

std::optional<nexus::editor::preview::AssetPreviewQueryResult>
EditorProjectPanel::query_asset_preview(
    nexus::editor::preview::AssetPreviewRequest request) const {
    if (!asset_preview_query_ || project_closing_) return std::nullopt;
    return asset_preview_query_(std::move(request));
}

std::uint64_t EditorProjectPanel::resolve_asset_preview_texture(
    nexus::editor::preview::AssetPreviewHandle handle) const {
    return asset_preview_texture_resolver_
        ? asset_preview_texture_resolver_(handle) : 0;
}

std::optional<nexus::editor::preview::AssetPreviewRequest>
EditorProjectPanel::texture_preview_request(const std::string& uuid, std::uint32_t extent) const {
    if (!asset_manager_ || project_closing_) return std::nullopt;
    const auto* entry = asset_manager_->asset_registry().find_by_uuid(uuid);
    if (!entry || entry->missing || entry->type != nexus::assets::AssetType::Texture) return std::nullopt;
    auto request = build_asset_preview_request(root_path_ / entry->relative_path, extent, extent, 1);
    if (request) request->priority = nexus::editor::preview::AssetPreviewPriority::Inspector;
    return request;
}

bool EditorProjectPanel::save_selected_material(std::string* error) {
    if (!selected_material_ || selected_asset_path_.empty()) {
        if (error) {
            *error = "No Material asset is selected";
        }
        return false;
    }

    if (!MaterialAssetSerializer::save(
            *selected_material_, selected_asset_path_, error))
        return false;
    submit_asset_event({
        ProjectAssetEventType::Modified,
        selected_asset_path_,
        {},
        selected_material_->handle.uuid});
    return true;
}

bool EditorProjectPanel::rename_selected_material_file(std::string* error) {
    if (!selected_material_ || selected_asset_path_.empty()) {
        if (error) *error = "No Material asset is selected";
        return false;
    }
    const std::string filename = sanitized_asset_filename(selected_material_->name);
    if (filename.empty()) {
        if (error) *error = "Material name cannot produce an empty file name";
        return false;
    }
    const std::filesystem::path destination =
        selected_asset_path_.parent_path() /
        (filename + std::string(MaterialAssetSerializer::kFileExtension));
    if (destination == selected_asset_path_) {
        return true;
    }
    std::error_code filesystem_error;
    if (std::filesystem::exists(destination, filesystem_error)) {
        if (error) *error = "A file already exists at '" + destination.string() + "'";
        return false;
    }
    if (!MaterialAssetSerializer::save(*selected_material_, selected_asset_path_, error)) {
        return false;
    }
    std::filesystem::rename(selected_asset_path_, destination, filesystem_error);
    if (filesystem_error) {
        if (error) *error = "Cannot rename Material file: " + filesystem_error.message();
        return false;
    }
    NEXUS_INFO("Material file renamed: '{}' -> '{}' ({})",
        selected_asset_path_.string(), destination.string(), selected_material_->handle.uuid);
    directory_cache_.move(selected_asset_path_, destination);
    submit_asset_event({
        ProjectAssetEventType::Moved,
        selected_asset_path_,
        destination,
        selected_material_->handle.uuid});
    selected_asset_path_ = destination;
    return true;
}

bool EditorProjectPanel::load_material(
    const std::filesystem::path& path,
    MaterialAsset& asset,
    std::string* error) const {
    return MaterialAssetSerializer::load(path, asset, error);
}

std::vector<std::filesystem::path> EditorProjectPanel::material_asset_paths() const {
    std::vector<std::filesystem::path> paths;
    if (asset_manager_) {
        for (const nexus::assets::AssetRegistryEntry& entry :
             asset_manager_->asset_registry().entries()) {
            if (entry.type == nexus::assets::AssetType::Material) {
                paths.push_back(root_path_ / entry.relative_path);
            }
        }
        std::sort(paths.begin(), paths.end());
        return paths;
    }

    const std::filesystem::path materials_path = root_path_ / "materials";
    std::error_code error;
    if (!std::filesystem::exists(materials_path, error)) {
        return paths;
    }

    for (const std::filesystem::directory_entry& entry :
         std::filesystem::recursive_directory_iterator(materials_path, error)) {
        if (error) {
            break;
        }
        if (entry.is_regular_file() &&
            entry.path().extension() == MaterialAssetSerializer::kFileExtension) {
            paths.push_back(entry.path());
        }
    }

    std::sort(paths.begin(), paths.end());
    return paths;
}

std::vector<std::filesystem::path> EditorProjectPanel::model_asset_paths() const {
    std::vector<std::filesystem::path> paths;
    if (asset_manager_) {
        // Imported model identities live in the Artifact Registry.  The
        // source Asset Registry currently contains authored Project assets
        // such as materials, so querying it for AssetType::Model always
        // produced an empty picker even after a successful FBX/glTF import.
        // Resolve each model Artifact UUID back to its source path through
        // the persistent registry so the picker continues to bind the stable
        // model UUID while presenting the user-owned source file.
        std::set<std::filesystem::path> unique_paths;
        for (const auto& entry :
             asset_manager_->artifact_registry().entries()) {
            if (entry.type != nexus::assets::AssetType::Model ||
                entry.missing) {
                continue;
            }
            const auto source =
                asset_manager_->reference_source_path(entry.handle.uuid);
            if (!source || source->empty()) continue;
            unique_paths.insert(source->lexically_normal());
        }
        paths.assign(unique_paths.begin(), unique_paths.end());
    }
    std::sort(paths.begin(), paths.end());
    return paths;
}

std::vector<std::string> EditorProjectPanel::take_deleted_model_uuids() {
    std::vector<std::string> result = std::move(deleted_model_uuids_);
    deleted_model_uuids_.clear();
    return result;
}

void EditorProjectPanel::report_model_runtime_detached(
    const std::string& model_uuid,
    double milliseconds,
    size_t cleanup_queued,
    uint64_t cleanup_queued_bytes) {
    if (model_uuid != delete_ui_model_uuid_) return;
    delete_runtime_detach_milliseconds_ = milliseconds;
    delete_cleanup_queued_ = cleanup_queued;
    delete_cleanup_queued_bytes_ = cleanup_queued_bytes;
    if (delete_click_time_ !=
            std::chrono::steady_clock::time_point{}) {
        delete_click_to_runtime_detach_milliseconds_ =
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() -
                delete_click_time_).count();
    }
    if (model_delete_job_.busy())
        delete_ui_state_ = ModelDeleteUiState::DeletingFiles;
}

std::optional<std::filesystem::path>
EditorProjectPanel::take_scene_open_request() {
    auto request = std::move(pending_scene_open_);
    pending_scene_open_.reset();
    return request;
}

bool EditorProjectPanel::take_scene_create_request() {
    return std::exchange(pending_scene_create_, false);
}

void EditorProjectPanel::clear_selection() {
    missing_selected_asset_path_.clear();
    asset_interactions_.clear(state_);
    selected_asset_identities_by_path_.clear();
    selected_asset_path_.clear();
    selected_material_.reset();
}

void EditorProjectPanel::record_asset_selection(const std::filesystem::path& path, bool additive) {
    missing_selected_asset_path_.clear();
    std::string uuid;
    if (asset_manager_) {
        const auto relative = path.lexically_relative(root_path_);
        if (const auto* entry = asset_manager_->asset_registry().find_by_path(relative))
            uuid = entry->handle.uuid;
        if (uuid.empty() && is_model_source(path)) {
            if (const auto model_uuid = asset_manager_->model_artifact_uuid_for_source(path)) uuid = *model_uuid;
        }
    }
    if (auto id = ProjectPanelState::identity(root_path_, path, uuid)) {
        if (!additive) selected_asset_identities_by_path_.clear();
        selected_asset_identities_by_path_[path.lexically_normal().generic_string()] = *id;
        state_.select(std::move(*id), additive);
    }
}

void EditorProjectPanel::remove_deleted_asset_selection(const std::filesystem::path& path) {
    const bool was_asset_inspector = state_.inspector_source == InspectorSelectionSource::ProjectAsset;
    const auto previous_path = selected_asset_path_;
    const auto old_primary = state_.primary_asset;
    const auto deleted = path.lexically_normal().generic_string();
    for (auto it = selected_asset_identities_by_path_.begin(); it != selected_asset_identities_by_path_.end();) {
        if (it->first == deleted || it->first.starts_with(deleted + "/")) {
            state_.remove_selection(it->second);
            it = selected_asset_identities_by_path_.erase(it);
        } else ++it;
    }
    if (!state_.primary_asset) {
        selected_asset_path_.clear(); selected_material_.reset();
        if (old_primary && was_asset_inspector) {
            missing_selected_asset_path_ = previous_path;
            state_.inspector_source = InspectorSelectionSource::ProjectAsset;
        }
    } else if (state_.primary_asset != old_primary) {
        selected_material_.reset();
        if (state_.primary_asset->kind == ProjectAssetIdentity::Kind::RelativePath)
            selected_asset_path_ = root_path_ / state_.primary_asset->value;
        else (void)selected_asset_path();
    }
}

void EditorProjectPanel::refresh_asset_selection_identity(const std::filesystem::path& path) {
    const auto selected = selected_asset_identities_by_path_.find(path.lexically_normal().generic_string());
    if (selected == selected_asset_identities_by_path_.end() || !asset_manager_) return;
    std::string uuid;
    if (const auto* asset = asset_manager_->asset_registry().find_by_path(path.lexically_relative(root_path_)))
        uuid = asset->handle.uuid;
    if (uuid.empty() && is_model_source(path))
        if (const auto model_uuid = asset_manager_->model_artifact_uuid_for_source(path)) uuid = *model_uuid;
    if (uuid.empty()) return;
    const ProjectAssetIdentity replacement{ProjectAssetIdentity::Kind::AssetUuid, uuid};
    const auto old = selected->second;
    if (old == replacement) return;
    for (auto& id : state_.selected_assets) if (id == old) id = replacement;
    if (state_.primary_asset == old) state_.primary_asset = replacement;
    if (state_.selection_anchor == old) state_.selection_anchor = replacement;
    selected->second = replacement;
}

void EditorProjectPanel::notify_asset_created(
    const std::filesystem::path& path) {
    submit_asset_event({ProjectAssetEventType::Created, path});
}

nexus::assets::PrefabCreationResult EditorProjectPanel::create_prefab_asset(
    const Scene& scene,
    const GameObjectId& root_id,
    const std::filesystem::path& target_path,
    std::optional<AssetHandle> prefab_asset_uuid) {
    auto result = nexus::assets::PrefabCreationService::create(
        project_context_, scene, root_id, target_path,
        std::move(prefab_asset_uuid));
    result = nexus::editor::PrefabCreationProjectUpdater::enqueue_created(
        std::move(result), asset_event_queue_);
    if (result.status == nexus::assets::PrefabCreationStatus::RegistryPending) {
        pending_prefab_creation_commits_[event_result_key(result.final_path)] = result;
    } else if (result.file_saved()) {
        completed_prefab_creations_.push_back(result);
    }
    return result;
}

std::vector<nexus::assets::PrefabCreationResult>
EditorProjectPanel::take_prefab_creation_results() {
    auto results = std::move(completed_prefab_creations_);
    completed_prefab_creations_.clear();
    return results;
}

void EditorProjectPanel::select_asset(const std::filesystem::path& path) {
    if (!path_is_inside_root(root_path_, path)) return;
    state_.navigate(path.parent_path());
    record_asset_selection(path);
    selected_asset_path_ = path;
}

bool EditorProjectPanel::submit_asset_event(
    ProjectAssetEvent event) {
    if (project_closing_) return false;
    return asset_event_queue_.submit(std::move(event));
}

std::vector<ProjectAssetEvent>
EditorProjectPanel::take_processed_asset_events() {
    std::vector<ProjectAssetEvent> events =
        std::move(processed_asset_events_);
    processed_asset_events_.clear();
    return events;
}

void EditorProjectPanel::ensure_assets_directory() {
    if (initialized_) {
        return;
    }

    std::error_code error;
    std::filesystem::create_directories(root_path_ / "scenes", error);
    std::filesystem::create_directories(root_path_ / "materials", error);
    std::filesystem::create_directories(root_path_ / "meshes", error);
    std::filesystem::create_directories(root_path_ / "textures", error);
    std::filesystem::create_directories(root_path_ / "shaders", error);

    if (error) {
        NEXUS_ERROR("Failed to create assets directory '{}': {}",
            root_path_.string(),
            error.message());
    }

    initialized_ = true;
    directory_cache_.set_root(root_path_);
}

bool EditorProjectPanel::start_file_operation(const std::filesystem::path& source,
    const std::filesystem::path& destination, bool remove) {
    if (project_closing_ || model_import_job_.busy() || model_delete_job_.busy() || file_operation_busy()) return false;
    if (file_mutation_guard_ && !file_mutation_guard_(source)) return false;
    nexus::editor::ProjectFileOperationRequest request;
    request.project = project_context_; request.source = source; request.destination = destination;
    request.operation = remove ? nexus::editor::ProjectFileOperation::Remove : nexus::editor::ProjectFileOperation::Move;
    request.cancelled = file_operation_cancel_ = std::make_shared<std::atomic_bool>(false);
    file_operation_generation_ = project_file_generation_;
    try {
        file_operation_ = std::async(std::launch::async, [request] { return nexus::editor::perform_project_file_operation(request); });
    } catch (const std::exception& error) {
        NEXUS_ERROR("Cannot queue Project file operation: {}", error.what());
        return false;
    }
    return true;
}

bool EditorProjectPanel::poll_file_operation() {
    if (!file_operation_.valid() || file_operation_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
    nexus::editor::ProjectFileOperationResult result;
    try { result = file_operation_.get(); }
    catch (const std::exception& error) {
        NEXUS_ERROR("Project file operation worker failed: {}", error.what());
        batch_delete_queue_.clear();
        return false;
    }
    if (!nexus::editor::project_file_result_current(file_operation_generation_, project_file_generation_, project_closing_)) return false;
    if (!result.success) {
        if(!batch_delete_queue_.empty()) {
            NEXUS_WARN("Batch delete stopped; {} remaining items were not removed",batch_delete_queue_.size());
            batch_delete_queue_.clear();
        }
        if (!result.cancelled) NEXUS_ERROR("Project file operation failed: {}", result.error);
        return false;
    }
    const bool removed = result.operation == nexus::editor::ProjectFileOperation::Remove;
    const auto remap = [&](const auto& path) {
        return nexus::editor::project_file_remapped_path(result.source, result.destination, path, result.directory);
    };
    for (const auto& [source, deletion] : result.model_deletions) {
        if (asset_manager_) asset_manager_->apply_model_delete_result(source, deletion);
        deleted_model_uuids_.push_back(deletion.model_artifact_uuid);
    }
    for (const auto& file : result.files) {
        submit_asset_event({removed ? ProjectAssetEventType::Deleted : ProjectAssetEventType::Moved,
            file, removed ? std::filesystem::path{} : remap(file)});
    }
    if (removed) {
        directory_cache_.remove(result.source);
        remove_deleted_asset_selection(result.source);
        if (state_.current_directory == result.source || nexus::editor::project_asset_descendant(result.source, state_.current_directory))
            state_.current_directory = result.source.parent_path();
        for (auto& directory : state_.navigation_history)
            if (directory == result.source || nexus::editor::project_asset_descendant(result.source, directory))
                directory = result.source.parent_path();
        if (cut_asset_path_ == result.source || nexus::editor::project_asset_descendant(result.source, cut_asset_path_)) cut_asset_path_.clear();
        NEXUS_WARN("Project asset removed; recoverable data retained at '{}' (not Scene Undo)",
            nexus::core::path_to_utf8(result.recovery_path));
    } else {
        if (result.directory) submit_asset_event({ProjectAssetEventType::Moved, result.source, result.destination});
        directory_cache_.move(result.source, result.destination);
        if (state_.current_directory == result.source || nexus::editor::project_asset_descendant(result.source, state_.current_directory))
            state_.current_directory = remap(state_.current_directory);
        if (result.directory)
            for (auto& directory : state_.navigation_history)
                if (directory == result.source || nexus::editor::project_asset_descendant(result.source, directory)) directory = remap(directory);
        cut_asset_path_.clear();
        NEXUS_INFO("Project asset moved: '{}' -> '{}'", nexus::core::path_to_utf8(result.source), nexus::core::path_to_utf8(result.destination));
    }
    context_item_path_.clear();
    return true;
}

void EditorProjectPanel::open_project_entry(const std::filesystem::path& path, bool directory) {
    if (directory) { state_.navigate(path); return; }
    const auto type = nexus::assets::asset_type_from_extension(path.extension().string());
    if (type == nexus::assets::AssetType::Scene) pending_scene_open_ = path;
    else if (type == nexus::assets::AssetType::InputAction) pending_input_actions_open_ = path;
    else if (type == nexus::assets::AssetType::Material) select_material(path);
    else {
        const auto result = platform_shell_.open_file(path.lexically_normal());
        if (!result.success) NEXUS_ERROR("Cannot open Project file: {}", result.message);
    }
}

void EditorProjectPanel::request_folder_rename(const std::filesystem::path& path) {
    folder_rename_path_ = path;
    std::snprintf(folder_rename_name_.data(), folder_rename_name_.size(), "%s", nexus::core::path_to_utf8(path.filename()).c_str());
}

void EditorProjectPanel::draw_common_file_actions(const std::filesystem::path& path, bool directory, bool mutate,bool delete_action) {
    const bool busy = project_closing_ || file_operation_busy() || model_import_job_.busy() || model_delete_job_.busy() || !batch_delete_queue_.empty();
    if (ImGui::MenuItem(nexus::editor::i18n::text("Open"))) open_project_entry(path, directory);
    if (ImGui::MenuItem(nexus::editor::i18n::text("Show in Explorer"))) {
        const auto result = platform_shell_.reveal(path.lexically_normal());
        if (!result.success) NEXUS_ERROR("Cannot reveal Project path: {}", result.message);
    }
    if (ImGui::MenuItem(nexus::editor::i18n::text("Copy Path")))
        ImGui::SetClipboardText(nexus::core::path_to_utf8(path.lexically_relative(project_context_.project_root)).c_str());
    if (ImGui::MenuItem(nexus::editor::i18n::text("Copy Absolute Path")))
        ImGui::SetClipboardText(nexus::core::path_to_utf8(path).c_str());
    ImGui::Separator();
    const bool writable_target = mutate && !busy && path != root_path_;
    if (ImGui::MenuItem(nexus::editor::i18n::text("Cut"), nullptr, false, writable_target)) cut_asset_path_ = path;
    if (directory && ImGui::MenuItem(nexus::editor::i18n::text("Paste"), nullptr, false, !busy && !cut_asset_path_.empty())) {
        pending_move_source_ = cut_asset_path_; pending_move_directory_ = path;
    }
    if (directory && ImGui::MenuItem(nexus::editor::i18n::text("Rename"), "F2", false, writable_target)) request_folder_rename(path);
    if (directory && delete_action && ImGui::MenuItem(nexus::editor::i18n::text("Delete"), "Delete", false, writable_target)) delete_candidate_path_ = path;
}

void EditorProjectPanel::draw_context_menu() {
    // Tree rows push their own IDs. Open only after TreePop, in the same ID
    // scope as BeginPopup; otherwise expanded folders silently lose the menu.
    if (context_popup_requested_) { ImGui::OpenPopup("ProjectContextMenu"); context_popup_requested_ = false; }
    if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && !ImGui::IsAnyItemHovered()) context_item_path_.clear();
    if (!ImGui::BeginPopupContextWindow(
            "ProjectContextMenu",
            ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
        return;
    }

    const bool project_busy = model_import_job_.busy() || model_delete_job_.busy() || file_operation_busy() || project_closing_ || !batch_delete_queue_.empty();
    const auto target = context_item_path_.empty() ? state_.current_directory : context_item_path_;
    draw_common_file_actions(target, true, !context_item_path_.empty());
    ImGui::Separator();
    ImGui::BeginDisabled(project_busy);
    if (ImGui::BeginMenu(nexus::editor::i18n::text("Create"))) {
        if (ImGui::MenuItem(nexus::editor::i18n::text("Folder")))
            request_create_folder(state_.current_directory);
        if (ImGui::MenuItem(nexus::editor::i18n::text("Scene"))) {
            pending_scene_create_ = true;
        }
        if (ImGui::MenuItem(nexus::editor::i18n::text("Material"))) {
            create_material_asset();
        }
        if (ImGui::MenuItem(nexus::editor::i18n::text("C# Script"))) {
            create_csharp_script_asset();
        }
        if (ImGui::MenuItem(nexus::editor::i18n::text("Input Actions"))) {
            create_input_action_asset();
        }
        ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem(nexus::editor::i18n::text("Import Model..."))) {
        import_model_asset();
    }
    if (ImGui::BeginMenu(nexus::editor::i18n::text("Model Import Options"))) {
        bool use_colors = import_settings_.use_vertex_colors;
        if (ImGui::Checkbox(nexus::editor::i18n::text("Use Vertex Colors"), &use_colors)) {
            auto loaded = nexus::core::ProjectSettingsService::load(project_context_);
            loaded.settings.import_defaults.use_vertex_colors = use_colors;
            std::string error;
            if (loaded.status == nexus::core::ProjectSettingsLoadStatus::DamagedUsingDefaults) {
                NEXUS_ERROR("Cannot change model import settings: {}", loaded.warning);
            } else if (nexus::core::ProjectSettingsService::save(project_context_, loaded.settings, &error)) {
                import_settings_.use_vertex_colors = use_colors;
            } else {
                NEXUS_ERROR("Cannot save model import settings: {}", error);
            }
        }
        ImGui::TextDisabled("%s", nexus::editor::i18n::text("Applies on import/reimport; source colors are retained."));
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem(nexus::editor::i18n::text("Clean Unused Artifacts"))) {
        clean_unused_artifacts();
    }
    if (ImGui::MenuItem(nexus::editor::i18n::text("Refresh"))) {
        if (asset_manager_) {
            asset_manager_->reload_material_assets();
            notify_refreshed_csharp_changes();
        }
        directory_cache_.request_full_rebuild();
        registry_refresh_started_at_ = std::chrono::steady_clock::now();
        reload_selected_material();
    }
    ImGui::EndDisabled();

    ImGui::EndPopup();
}

void EditorProjectPanel::queue_external_file_drop(
    std::vector<std::filesystem::path> paths, float x, float y) {
    if (project_closing_ || paths.empty() || external_file_drops_.size() >= 8) return;
    if (paths.size()>64) paths.resize(64);
    external_file_drops_.push_back({std::move(paths),x,y});
}

void EditorProjectPanel::consume_external_file_drop(const std::filesystem::path& directory, bool window_background) {
    if (external_file_drops_.empty() || (!window_background && !ImGui::IsItemVisible())) return;
    const auto window=ImGui::GetWindowPos(), size=ImGui::GetWindowSize();
    const auto a=window_background ? window : ImGui::GetItemRectMin();
    const auto b=window_background ? ImVec2(window.x+size.x,window.y+size.y) : ImGui::GetItemRectMax();
    const auto viewport=ImGui::GetMainViewport()->Pos;
    for (auto it=external_file_drops_.begin(); it!=external_file_drops_.end();) {
        const ImVec2 point(it->x+viewport.x,it->y+viewport.y);
        if (point.x<a.x || point.y<a.y || point.x>=b.x || point.y>=b.y ||
            point.x<window.x || point.y<window.y || point.x>=window.x+size.x || point.y>=window.y+size.y) {
            ++it; continue;
        }
        if (directory.empty()) {
            NEXUS_WARN("外部模型不能拖到普通文件或导航项上，请选择文件夹或网格空白");
            it=external_file_drops_.erase(it); continue;
        }
        for (const auto& path : it->paths) {
            if (!is_model_source(path)) {
                NEXUS_WARN("外部拖入当前仅支持模型文件，不支持文件夹或其他文件：{}",
                    nexus::core::path_to_utf8(path));
                continue;
            }
            if (pending_external_imports_.size()>=64) {
                NEXUS_WARN("模型导入队列已满，剩余文件未添加"); break;
            }
            pending_external_imports_.emplace_back(path,directory);
        }
        it=external_file_drops_.erase(it);
    }
}

void EditorProjectPanel::request_create_folder(const std::filesystem::path& parent) {
    create_folder_parent_=parent;
    std::snprintf(create_folder_name_.data(),create_folder_name_.size(),"%s","New Folder");
    create_folder_error_.clear(); create_folder_focus_=true;
}

void EditorProjectPanel::draw_create_folder_popup() {
    if (create_folder_parent_.empty()) return;
    const auto title=std::string(nexus::editor::i18n::text("New Folder"))+"###CreateProjectFolder";
    ImGui::OpenPopup(title.c_str());
    if (!ImGui::BeginPopupModal(title.c_str(),nullptr,ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextWrapped("%s",nexus::core::path_to_utf8(create_folder_parent_).c_str());
    if (create_folder_focus_) { ImGui::SetKeyboardFocusHere(); create_folder_focus_=false; }
    const bool enter=ImGui::InputText("##FolderName",create_folder_name_.data(),create_folder_name_.size(),
        ImGuiInputTextFlags_EnterReturnsTrue);
    if (!create_folder_error_.empty()) ImGui::TextWrapped("%s",create_folder_error_.c_str());
    if (ImGui::Button(nexus::editor::i18n::text("Create")) || enter) {
        if (nexus::editor::valid_project_folder_name(create_folder_name_.data())) {
            pending_folder_create_=true; ImGui::CloseCurrentPopup();
        } else create_folder_error_="文件夹名称无效，不能包含路径分隔符、保留名称或尾部空格/句点";
    }
    ImGui::SameLine();
    if (ImGui::Button(nexus::editor::i18n::text("Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        create_folder_parent_.clear(); ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void EditorProjectPanel::request_selection_delete() {
    if(project_closing_||file_operation_busy()||model_import_job_.busy()||model_delete_job_.busy()||
        !batch_delete_queue_.empty()||state_.selected_assets.empty()) return;
    std::vector<std::filesystem::path> paths;
    std::set<std::pair<ProjectAssetIdentity::Kind,std::string>> wanted;
    for(const auto& id:state_.selected_assets) wanted.emplace(id.kind,id.value);
    for(const auto& [path,id]:selected_asset_identities_by_path_) {
        if(wanted.contains({id.kind,id.value})) paths.emplace_back(path);
    }
    if(paths.size()!=wanted.size()) {
        NEXUS_WARN("Selection changed; refresh and select the assets again before deleting"); return;
    }
    const auto roots=project_delete_roots(root_path_,std::move(paths));
    if(!roots) { NEXUS_WARN("Delete rejected: selection contains invalid paths or protected Assets root"); return; }
    batch_delete_candidates_=*roots;
    batch_delete_generation_=project_file_generation_;
}

void EditorProjectPanel::advance_batch_delete() {
    if(batch_delete_generation_!=project_file_generation_||project_closing_) {batch_delete_queue_.clear();return;}
    if(batch_delete_queue_.empty()||file_operation_busy()||model_import_job_.busy()||model_delete_job_.busy()) return;
    const auto path=batch_delete_queue_.front();
    if(!start_file_operation(path,{},true)) {
        NEXUS_WARN("Batch delete stopped before '{}'; {} items unchanged",nexus::core::path_to_utf8(path),batch_delete_queue_.size());
        batch_delete_queue_.clear(); return;
    }
    batch_delete_queue_.pop_front();
}

void EditorProjectPanel::draw_batch_delete_confirmation() {
    if(batch_delete_candidates_.empty()) return;
    if(batch_delete_generation_!=project_file_generation_||project_closing_) {batch_delete_candidates_.clear();return;}
    const auto title=std::string(nexus::editor::i18n::text("Delete selected assets?"))+"###ProjectBatchDelete";
    ImGui::OpenPopup(title.c_str());
    ImGui::SetNextWindowSize(ImVec2(EditorTheme::px(460),0),ImGuiCond_Appearing);
    if(ImGui::BeginPopupModal(title.c_str(),nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("%zu %s",batch_delete_candidates_.size(),nexus::editor::i18n::text("selected items"));
        ImGui::BeginChild("DeleteTargets",ImVec2(0,std::min(EditorTheme::px(180),ImGui::GetTextLineHeightWithSpacing()*batch_delete_candidates_.size()+8)),true);
        for(const auto& path:batch_delete_candidates_) ImGui::TextUnformatted(nexus::core::path_to_utf8(path.lexically_relative(root_path_)).c_str());
        ImGui::EndChild();
        ImGui::TextWrapped("%s",nexus::editor::i18n::text("Files move to Library/DeletedAssets for recovery. This is not Scene Undo. References may become Missing."));
        ImGui::TextWrapped("%s",nexus::editor::i18n::text("Processed in order. On failure, completed removals stay recoverable and remaining items are untouched."));
        if(ImGui::Button(nexus::editor::i18n::text("Delete"))) {
            batch_delete_queue_.clear();
            batch_delete_queue_.insert(batch_delete_queue_.end(),batch_delete_candidates_.begin(),batch_delete_candidates_.end());
            batch_delete_candidates_.clear(); ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if(ImGui::Button(nexus::editor::i18n::text("Cancel"))||ImGui::IsKeyPressed(ImGuiKey_Escape,false)) {
            batch_delete_candidates_.clear(); ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void EditorProjectPanel::draw_delete_confirmation() {
    if (delete_candidate_path_.empty()) {
        delete_preview_ready_ = false;
        delete_preview_success_ = false;
        delete_preview_ = {};
        delete_preview_error_.clear();
        return;
    }
    const auto delete_title = std::string(nexus::editor::i18n::text("Delete Project Asset?")) + "###DeleteProjectAsset";
    ImGui::OpenPopup(delete_title.c_str());
    ImGui::SetNextWindowSizeConstraints(ImVec2(ImGui::GetFontSize()*30.0f, 0),
        ImVec2(ImGui::GetFontSize()*44.0f, std::numeric_limits<float>::max()));
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f,0.5f));
    if (ImGui::BeginPopupModal(
            delete_title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Delete '%s'?", nexus::core::path_to_utf8(delete_candidate_path_.filename()).c_str());
        if (is_model_source(delete_candidate_path_)) {
            ImGui::TextDisabled(
                "The source, .meta, and non-shared generated Artifacts "
                "will be removed.");
            ImGui::TextDisabled(
                "Scene references will become Missing Model references.");
            if (!delete_preview_ready_) {
                nexus::assets::ModelAssetDeletionService service;
                delete_preview_ = {};
                delete_preview_error_.clear();
                delete_preview_success_ = service.analyze(
                    delete_candidate_path_,
                    delete_preview_,
                    &delete_preview_error_,
                    project_context_.artifact_registry_path());
                delete_preview_ready_ = true;
            }
            if (delete_preview_success_) {
                ImGui::Separator();
                ImGui::Text(
                    "Artifacts: %zu Model, %zu Mesh, %zu Material, "
                    "%zu Texture",
                    delete_preview_.models, delete_preview_.meshes,
                    delete_preview_.materials, delete_preview_.textures);
                ImGui::Text(
                    "Shared Artifacts preserved: %zu",
                    delete_preview_.shared_preserved);
            } else {
                ImGui::TextColored(
                    EditorTheme::color(EditorTheme::ColorToken::Error),
                    "Cannot analyze deletion: %s",
                    delete_preview_error_.c_str());
            }
        } else {
            ImGui::TextWrapped("%s", nexus::editor::i18n::text("Files move to Library/DeletedAssets for recovery. This is not Scene Undo. References may become Missing."));
        }
        const bool can_delete =
            !is_model_source(delete_candidate_path_) || delete_preview_success_;
        ImGui::BeginDisabled(!can_delete);
        if (ImGui::Button(nexus::editor::i18n::text("Delete"))) {
            delete_click_time_ = std::chrono::steady_clock::now();
            pending_delete_path_ = delete_candidate_path_;
            pending_delete_model_uuid_ =
                is_model_source(delete_candidate_path_)
                    ? delete_preview_.model_artifact_uuid
                    : std::string{};
            pending_delete_source_uuid_ =
                is_model_source(delete_candidate_path_)
                    ? delete_preview_.source_uuid
                    : std::string{};
            if (is_model_source(delete_candidate_path_))
                directory_cache_.remove(delete_candidate_path_);
            delete_candidate_path_.clear();
            delete_preview_ready_ = false;
            delete_preview_success_ = false;
            delete_preview_ = {};
            delete_preview_error_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button(nexus::editor::i18n::text("Cancel"))) {
            delete_candidate_path_.clear();
            delete_preview_ready_ = false;
            delete_preview_success_ = false;
            delete_preview_ = {};
            delete_preview_error_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void EditorProjectPanel::draw_rename_popup() {
    if (!folder_rename_path_.empty()) {
        const auto title = std::string(nexus::editor::i18n::text("Rename Folder")) + "###RenameProjectFolder";
        ImGui::OpenPopup(title.c_str());
        ImGui::SetNextWindowSizeConstraints(ImVec2(ImGui::GetFontSize()*30.0f, 0),
            ImVec2(ImGui::GetFontSize()*44.0f, std::numeric_limits<float>::max()));
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f,0.5f));
        if (ImGui::BeginPopupModal(title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextWrapped("%s", nexus::core::path_to_utf8(folder_rename_path_).c_str());
            ImGui::InputText("##FolderRenameName", folder_rename_name_.data(), folder_rename_name_.size());
            const bool valid = nexus::editor::valid_project_folder_name(folder_rename_name_.data());
            if (!valid) ImGui::TextDisabled("Invalid folder name.");
            ImGui::BeginDisabled(!valid);
            if (ImGui::Button(nexus::editor::i18n::text("Rename"))) {
                pending_rename_source_ = folder_rename_path_;
                pending_rename_destination_ = folder_rename_path_.parent_path() / nexus::core::path_from_utf8(folder_rename_name_.data());
                folder_rename_path_.clear(); ImGui::CloseCurrentPopup();
            }
            ImGui::EndDisabled(); ImGui::SameLine();
            if (ImGui::Button(nexus::editor::i18n::text("Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                folder_rename_path_.clear(); ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }
    // Lifecycle reconciliation only; the actual editor is inline in the name area.
    if (rename_candidate_path_.empty() || project_closing_ ||
        (rename_begin_frame_ < ImGui::GetFrameCount() &&
         rename_last_draw_frame_ != ImGui::GetFrameCount())) {
        rename_candidate_path_.clear();
        rename_identity_.reset();
        rename_focus_requested_ = false;
    }
}

std::optional<std::filesystem::path> EditorProjectPanel::resolve_model_drag(
    const void* data, size_t size) const {
    if(!asset_manager_ || project_closing_) return {};
    auto drag=nexus::editor::read_model_asset_drag(data,size,
        project_context_.project_uuid,model_drag_generation_,model_drag_scene_generation_);
    if(!drag) return {};
    const auto path=nexus::editor::resolve_model_drop_source(drag->source.data(),
        asset_manager_->persistent_artifact_registry().entries(),project_context_.assets_root);
    return path && is_model_source(*path)?path:std::nullopt;
}

void EditorProjectPanel::accept_material_drop(
    const std::filesystem::path& destination_directory) {
    consume_external_file_drop(destination_directory);
    if (!ImGui::BeginDragDropTarget()) {
        return;
    }
    if (const ImGuiPayload* payload =
            ImGui::AcceptDragDropPayload(kMaterialDragPayload)) {
        const char* source_text = static_cast<const char*>(payload->Data);
        if (source_text && payload->DataSize > 1) {
            pending_move_source_ = std::filesystem::path(source_text);
            pending_move_directory_ = destination_directory;
        }
    }
    if (const ImGuiPayload* payload =
            ImGui::AcceptDragDropPayload(kModelDragPayload)) {
        if (const auto source = resolve_model_drag(payload->Data, payload->DataSize)) {
            pending_move_source_ = *source;
            pending_move_directory_ = destination_directory;
        }
    }
    if (const ImGuiPayload* payload =
            ImGui::AcceptDragDropPayload(kProjectAssetDragPayload)) {
        const char* source_text = static_cast<const char*>(payload->Data);
        if (source_text && payload->DataSize > 1) {
            pending_move_source_ = std::filesystem::path(source_text);
            pending_move_directory_ = destination_directory;
        }
    }
    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(
            nexus::editor::kHierarchyObjectDragPayload, ImGuiDragDropFlags_AcceptBeforeDelivery)) {
        const auto drag=nexus::editor::decode_hierarchy_drag(payload->Data,payload->DataSize,hierarchy_drag_scope_);
        std::error_code error;
        const bool is_directory =
            std::filesystem::is_directory(destination_directory, error) && !error;
        const auto permissions = is_directory
            ? std::filesystem::status(destination_directory, error).permissions()
            : std::filesystem::perms::none;
        const bool writable = !error &&
            (permissions & (std::filesystem::perms::owner_write |
                std::filesystem::perms::group_write |
                std::filesystem::perms::others_write)) !=
                std::filesystem::perms::none;
        auto validation = nexus::editor::validate_project_prefab_drop_target(
            root_path_, destination_directory, is_directory, writable);
        if(!drag || drag->roots.size()!=1)validation={false,"Prefab 保存只接受当前 Scene 的一个有效对象根"};
        if (validation.allowed &&
            !path_is_inside_root(root_path_, destination_directory))
            validation = {false, "Prefab 只能保存到当前项目 Assets 目录"};
        if (validation.allowed && !game_object_prefab_drop_handler_)
            validation = {false, "Prefab 创建服务当前不可用"};
        if (!validation.allowed) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);
            ImGui::SetTooltip("%s", validation.reason.c_str());
        } else {
            ImGui::SetTooltip("创建 Prefab 到：%s",
                nexus::core::path_to_utf8(destination_directory).c_str());
        }
        if (nexus::editor::should_dispatch_project_prefab_drop(
                payload->IsDelivery(), validation.allowed,
                ImGui::GetFrameCount(), game_object_prefab_drop_frame_)) {
            game_object_prefab_drop_frame_ = ImGui::GetFrameCount();
            const auto result = game_object_prefab_drop_handler_(
                drag->roots.front(), destination_directory);
            if (!result.success && !result.message.empty())
                NEXUS_ERROR("Create Prefab from Project drop failed: {}",
                    result.message);
        }
    }
    ImGui::EndDragDropTarget();
}

void EditorProjectPanel::reject_game_object_prefab_drop(const char* reason) {
    if (!ImGui::BeginDragDropTarget()) return;
    if (ImGui::AcceptDragDropPayload(
            nexus::editor::kHierarchyObjectDragPayload, ImGuiDragDropFlags_AcceptBeforeDelivery)) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);
        ImGui::SetTooltip("%s", reason);
    }
    ImGui::EndDragDropTarget();
}

bool EditorProjectPanel::process_pending_file_operations() {
    bool changed = false;
    if (file_operation_busy()) return false;
    if (!pending_rename_source_.empty() && !is_model_source(pending_rename_source_)) {
        auto source = std::exchange(pending_rename_source_, {});
        auto destination = std::exchange(pending_rename_destination_, {});
        if (source != destination) start_file_operation(source, destination, false);
        return false;
    }
    if (!pending_move_source_.empty() && !is_model_source(pending_move_source_)) {
        auto source = std::exchange(pending_move_source_, {});
        auto parent = std::exchange(pending_move_directory_, {});
        if (source != parent / source.filename()) start_file_operation(source, parent / source.filename(), false);
        return false;
    }
    if (!pending_delete_path_.empty() && !is_model_source(pending_delete_path_)) {
        const auto source = std::exchange(pending_delete_path_, {});
        start_file_operation(source, {}, true);
        return false;
    }
    if (pending_folder_create_) {
        pending_folder_create_ = false;
        const auto created = nexus::editor::create_project_folder(root_path_,
            create_folder_parent_,create_folder_name_.data(),create_folder_error_);
        if (!created.empty()) {
            directory_cache_.insert(created);
            // Directories are cache entries, not assets: don't invent a Registry UUID.
            directory_cache_.notify_content_changed(created.parent_path());
            directory_cache_.mark_dirty(created.parent_path());
            state_.navigate(created);
            create_folder_parent_.clear(); changed = true;
        }
    }
    if (!pending_rename_destination_.empty() &&
        !rename_candidate_path_.empty()) {
        // Kept for defensive compatibility; the modal clears its candidate.
        pending_rename_destination_.clear();
    }
    if (!pending_rename_destination_.empty()) {
        const std::filesystem::path destination =
            pending_rename_destination_;
        pending_rename_destination_.clear();
        const std::filesystem::path source = std::exchange(pending_rename_source_,{});
        std::string move_error;
        bool renamed = false;
        if (!source.empty() && is_model_source(source)) {
            renamed = move_model_asset(source, destination, &move_error);
            if (renamed) {
                directory_cache_.move(
                    nexus::assets::model_meta_path(source),
                    nexus::assets::model_meta_path(destination));
            }
        } else if (!source.empty()) {
            std::error_code filesystem_error;
            if (std::filesystem::exists(destination, filesystem_error)) {
                move_error = "Destination already exists";
            } else {
                std::filesystem::rename(
                    source, destination, filesystem_error);
                renamed = !filesystem_error;
                if (filesystem_error)
                    move_error = filesystem_error.message();
            }
        }
        if (renamed) {
            directory_cache_.move(source, destination);
            submit_asset_event({
                ProjectAssetEventType::Moved,
                source,
                destination});
            selected_asset_path_ = destination;
            NEXUS_INFO(
                "Project asset renamed: '{}' -> '{}'",
                source.string(), destination.string());
            changed = true;
        } else if (!move_error.empty()) {
            NEXUS_ERROR("Cannot rename Project Asset: {}", move_error);
        }
    }
    if (!pending_move_source_.empty() && !pending_move_directory_.empty()) {
        const std::filesystem::path source = pending_move_source_;
        const std::filesystem::path destination =
            pending_move_directory_ / source.filename();
        pending_move_source_.clear();
        pending_move_directory_.clear();
        if (!path_is_inside_root(root_path_, source) ||
            !path_is_inside_root(root_path_, pending_move_directory_.empty()
                ? destination.parent_path()
                : pending_move_directory_)) {
            NEXUS_ERROR("Cannot move a Project asset outside the asset root");
        } else if (source != destination) {
            std::error_code error;
            if (std::filesystem::exists(destination, error)) {
                NEXUS_ERROR("Cannot move Project asset: destination already exists '{}'",
                    destination.string());
            } else {
                std::string model_move_error;
                bool move_succeeded = true;
                if (is_model_source(source)) {
                    move_succeeded = move_model_asset(
                        source, destination, &model_move_error);
                    if (!move_succeeded) {
                        NEXUS_ERROR(
                            "Cannot move Model Asset '{}' to '{}': {}",
                            source.string(), destination.string(),
                            model_move_error);
                    }
                } else {
                    std::filesystem::rename(source, destination, error);
                    move_succeeded = !error;
                }
                if (error) {
                    NEXUS_ERROR("Cannot move Project asset '{}' to '{}': {}",
                        source.string(), destination.string(), error.message());
                } else if (move_succeeded) {
                    directory_cache_.move(source, destination);
                    if (is_model_source(source)) {
                        directory_cache_.move(
                            nexus::assets::model_meta_path(source),
                            nexus::assets::model_meta_path(destination));
                    }
                    submit_asset_event({
                        ProjectAssetEventType::Moved,
                        source,
                        destination});
                    NEXUS_INFO("Project asset moved: '{}' -> '{}'",
                        source.string(), destination.string());
                    changed = true;
                }
            }
        }
    }

    if (!pending_delete_path_.empty()) {
        const std::filesystem::path path = pending_delete_path_;
        pending_delete_path_.clear();
        std::error_code error;
        if (!path_is_inside_root(root_path_, path)) {
            NEXUS_ERROR("Cannot delete a file outside the Project asset root: '{}'",
                path.string());
        } else if (is_model_source(path)) {
            bool runtime_detach_queued = false;
            const std::string delete_model_uuid =
                pending_delete_model_uuid_;
            if (!pending_delete_model_uuid_.empty()) {
                deleted_model_uuids_.push_back(pending_delete_model_uuid_);
                runtime_detach_queued = true;
                NEXUS_INFO(
                    "Model runtime detach queued before asset deletion: "
                    "'{}' uuid='{}'",
                    path.string(),
                    pending_delete_model_uuid_);
                pending_delete_model_uuid_.clear();
            }
            ModelDeleteJobRequest request;
            request.source_path = path;
            request.artifact_root = project_context_.artifact_root();
            request.registry_path =
                project_context_.artifact_registry_path();
            delete_ui_state_ = ModelDeleteUiState::RuntimeDetached;
            delete_ui_source_ = path;
            delete_ui_model_uuid_ = delete_model_uuid;
            delete_ui_source_uuid_ = pending_delete_source_uuid_;
            pending_delete_source_uuid_.clear();
            delete_ui_error_.clear();
            delete_runtime_detach_milliseconds_ = 0.0;
            delete_click_to_runtime_detach_milliseconds_ = 0.0;
            delete_cleanup_queued_ = 0;
            delete_cleanup_queued_bytes_ = 0;
            std::string deletion_error;
            if (!model_delete_job_.start(std::move(request), &deletion_error)) {
                NEXUS_ERROR(
                    "Cannot queue Model Asset delete '{}': {}",
                    path.string(),
                    deletion_error);
                if (runtime_detach_queued && !deleted_model_uuids_.empty())
                    deleted_model_uuids_.pop_back();
                directory_cache_.insert(path);
                delete_ui_state_ = ModelDeleteUiState::Failed;
                delete_ui_error_ = deletion_error;
            } else {
                active_delete_source_ = path;
                NEXUS_INFO("Model delete queued: '{}'", path.string());
                remove_deleted_asset_selection(path);
            }
        } else if (std::filesystem::remove(path, error)) {
            std::string deleted_uuid;
            if (asset_manager_) {
                const auto relative = path.lexically_normal().lexically_relative(
                    root_path_.lexically_normal());
                if (const auto* registered =
                        asset_manager_->asset_registry().find_by_path(relative))
                    deleted_uuid = registered->handle.uuid;
            }
            directory_cache_.remove(path);
            remove_deleted_asset_selection(path);
            submit_asset_event({
                path.extension() == ".meta"
                    ? ProjectAssetEventType::MetaDeleted
                    : ProjectAssetEventType::Deleted,
                path, {}, deleted_uuid});
            if (nexus::assets::asset_type_from_extension(
                    path.extension().string()) ==
                nexus::assets::AssetType::CSharpScript) {
                const std::filesystem::path meta = path.string() + ".meta";
                std::error_code meta_error;
                if (std::filesystem::remove(meta, meta_error)) {
                    directory_cache_.remove(meta);
                    submit_asset_event({ProjectAssetEventType::MetaDeleted,
                        meta, {}, deleted_uuid});
                } else if (meta_error) {
                    NEXUS_WARN("C# Script source deleted but metadata removal failed '{}': {}",
                        meta.string(), meta_error.message());
                }
            }
            NEXUS_WARN("Project asset deleted permanently: '{}'", path.string());
            changed = true;
        } else {
            NEXUS_ERROR("Cannot delete Project asset '{}': {}",
                path.string(), error ? error.message() : "file was not found");
        }
    }
    return changed;
}

void EditorProjectPanel::create_material_asset() {
    const std::filesystem::path materials_path = state_.current_directory.empty() ? root_path_ : state_.current_directory;
    std::error_code directory_error;
    std::filesystem::create_directories(materials_path, directory_error);
    if (directory_error) {
        NEXUS_ERROR("Failed to create material directory '{}': {}",
            materials_path.string(),
            directory_error.message());
        return;
    }

    std::filesystem::path asset_path = materials_path / "Material.mat";
    for (int suffix = 1; std::filesystem::exists(asset_path); ++suffix) {
        asset_path = materials_path / ("Material " + std::to_string(suffix) + ".mat");
    }

    MaterialAsset asset{};
    asset.handle.uuid = generate_asset_uuid();
    asset.name = asset_path.stem().string();

    std::string save_error;
    if (!MaterialAssetSerializer::save(asset, asset_path, &save_error)) {
        NEXUS_ERROR("Failed to create Material asset '{}': {}", asset_path.string(), save_error);
        return;
    }

    NEXUS_INFO("Material asset created: '{}' ({})", asset_path.string(), asset.handle.uuid);
    directory_cache_.insert(asset_path);
    submit_asset_event({
        ProjectAssetEventType::Created,
        asset_path,
        {},
        asset.handle.uuid});
    select_material(asset_path);
}

void EditorProjectPanel::create_csharp_script_asset() {
    create_script_directory_ = state_.current_directory;
    if (create_script_directory_.empty() || !path_is_inside_root(root_path_, create_script_directory_))
        create_script_directory_ = root_path_;
    create_script_name_.fill('\0');
    std::snprintf(create_script_name_.data(), create_script_name_.size(), "%s", "NewScript");
    create_script_error_.clear();
    create_script_requested_ = true;
}

void EditorProjectPanel::draw_create_script_popup() {
    if (create_script_requested_) {
        ImGui::OpenPopup(nexus::editor::i18n::text("Create C# Script###CreateScript"));
        create_script_requested_ = false;
    }
    if (!ImGui::BeginPopupModal(nexus::editor::i18n::text("Create C# Script###CreateScript"), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    if (project_closing_ || create_script_directory_.empty() ||
        !path_is_inside_root(root_path_, create_script_directory_)) {
        ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return;
    }
    ImGui::TextUnformatted(nexus::editor::i18n::text("Script name (without .cs)"));
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 28.0f);
    const bool enter = ImGui::InputText("##ScriptName", create_script_name_.data(),
        create_script_name_.size(), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    const std::string name = create_script_name_.data();
    auto validation = nexus::editor::script_creation_name_error(name);
    std::error_code check_error;
    const auto target = create_script_directory_ / (name + ".cs");
    if (validation.empty() && !nexus::editor::project_asset_descendant(root_path_, target))
        validation = "Script destination must be inside Assets.";
    if (validation.empty() && (std::filesystem::exists(target, check_error) ||
        std::filesystem::exists(std::filesystem::path(target.wstring() + L".meta"), check_error)))
        validation = "A script or its metadata already exists with this name.";
    if (check_error) validation = check_error.message();
    if (!validation.empty()) ImGui::TextWrapped("%s", nexus::editor::i18n::text(validation.c_str()));
    if (!create_script_error_.empty()) ImGui::TextWrapped("%s", create_script_error_.c_str());
    ImGui::BeginDisabled(!validation.empty());
    const bool create = ImGui::Button(nexus::editor::i18n::text("Create")) || (enter && validation.empty());
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool cancel = ImGui::Button(nexus::editor::i18n::text("Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape);
    if (cancel) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
    if (!create) { ImGui::EndPopup(); return; }
    // Capture the directory when opening: navigation/selection cannot retarget creation.
    const auto create_file = [&]() {
    create_script_error_.clear();
    const std::filesystem::path directory = create_script_directory_;

    std::error_code filesystem_error;
    std::filesystem::create_directories(directory, filesystem_error);
    if (filesystem_error) {
        create_script_error_ = filesystem_error.message();
        NEXUS_ERROR("Failed to create Script directory '{}': {}",
            directory.string(), filesystem_error.message());
        return;
    }

    const std::string class_name = name;
    std::filesystem::path asset_path = directory / (class_name + ".cs");

    const std::string type_id = "script." + generate_asset_uuid();
    const std::filesystem::path temporary = directory / (class_name + "." + generate_asset_uuid() + ".tmp");
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        output << nexus::editor::script_creation_source(class_name, type_id);
        output.flush();
        output.close();
        if (!output) {
            create_script_error_ = "Failed to write C# Script. Check directory permissions.";
            std::filesystem::remove(temporary, filesystem_error);
            NEXUS_ERROR("Failed to write C# Script '{}'.", asset_path.string());
            return;
        }
    }
    std::filesystem::rename(temporary, asset_path, filesystem_error);
    if (filesystem_error) {
        create_script_error_ = filesystem_error.message();
        std::error_code cleanup_error;
        std::filesystem::remove(temporary, cleanup_error);
        NEXUS_ERROR("Failed to publish C# Script '{}': {}",
            asset_path.string(), filesystem_error.message());
        return;
    }

    NEXUS_INFO("C# Script created: '{}' TypeId='{}'",
        asset_path.string(), type_id);
    directory_cache_.insert(directory);
    directory_cache_.insert(asset_path);
    submit_asset_event({ProjectAssetEventType::Created, asset_path});
    select_asset(asset_path);
    ImGui::CloseCurrentPopup();
    };
    create_file();
    ImGui::EndPopup();
}

void EditorProjectPanel::create_input_action_asset() {
    std::filesystem::path directory = state_.current_directory;
    if (directory.empty() || !path_is_inside_root(root_path_, directory))
        directory = root_path_;

    std::error_code filesystem_error;
    std::filesystem::create_directories(directory, filesystem_error);
    if (filesystem_error) {
        NEXUS_ERROR("Failed to create Input Action directory '{}': {}",
            directory.string(), filesystem_error.message());
        return;
    }

    std::filesystem::path asset_path =
        directory / "Default Input Actions.input";
    for (int suffix = 1; std::filesystem::exists(asset_path); ++suffix) {
        asset_path = directory /
            ("Default Input Actions " + std::to_string(suffix) + ".input");
    }

    auto created = nexus::editor::InputActionAssetCreationService::create_default(
        project_context_, asset_path, asset_event_queue_);
    if (!created.status.success()) {
        NEXUS_ERROR("Failed to create Input Action Asset '{}': {} ({})",
            asset_path.string(), created.status.message,
            created.status.diagnostic);
        return;
    }

    directory_cache_.insert(directory);
    directory_cache_.insert(asset_path);
    select_asset(asset_path);
    NEXUS_INFO("Input Action Asset created: '{}' ({})",
        asset_path.string(), created.asset_uuid);
}

void EditorProjectPanel::notify_refreshed_csharp_changes() {
    if (!asset_manager_) return;
    bool changed = false;
    for (const auto& change : asset_manager_->last_asset_registry_changes()) {
        const auto script = [](const auto& entry) {
            return entry && entry->type ==
                nexus::assets::AssetType::CSharpScript;
        };
        if (script(change.previous) || script(change.current)) {
            changed = true;
            break;
        }
    }
    if (changed) script_compilation_service_->request_compile();
}

void EditorProjectPanel::import_model_asset(const std::filesystem::path& directory) {
    const auto target = directory.empty() ? state_.current_directory : directory;
    const std::optional<std::filesystem::path> source =
        choose_model_source_file();
    if (!source) {
        return;
    }
    import_model_asset_from_path(*source,target);
}

void EditorProjectPanel::import_model_asset_from_path(
    const std::filesystem::path& source, const std::filesystem::path& directory) {
    if (project_closing_) return;
    if (!is_model_source(source)) {
        NEXUS_ERROR("Unsupported model format: '{}'", source.string());
        return;
    }
    if (model_import_job_.busy() || file_operation_busy()) {
        NEXUS_WARN(
            "Model import already active: '{}'",
            active_import_source_.string());
        return;
    }
    nexus::assets::ModelImportRequest request;
    request.source_path = source;
    request.settings = import_settings_;
    request.asset_root = root_path_;
    request.destination_directory = directory.empty() ? state_.current_directory : directory;
    request.artifact_root = project_context_.artifact_root();
    request.artifact_registry_path =
        project_context_.artifact_registry_path();
    std::string start_error;
    if (!model_import_job_.start(std::move(request), &start_error)) {
        NEXUS_ERROR(
            "Cannot queue Model import '{}': {}",
            source.string(), start_error);
        return;
    }
    active_import_source_ = source;
    const std::string normalized = source.lexically_normal().generic_string();
    const std::string asset_root = root_path_.lexically_normal().generic_string();
    active_import_reimport_ = normalized == asset_root ||
        normalized.starts_with(asset_root + "/");
    import_started_at_ = std::chrono::steady_clock::now();
    last_import_status_.clear();
    NEXUS_INFO("Model import queued: '{}'", source.string());
}

bool EditorProjectPanel::poll_model_import_job() {
    std::optional<ModelImportJobResult> completed =
        model_import_job_.take_result();
    if (!completed) return false;
    const bool succeeded = completed->success;
    finish_model_import(std::move(*completed));
    active_import_source_.clear();
    return succeeded;
}

bool EditorProjectPanel::poll_model_delete_job() {
    std::optional<ModelDeleteJobResult> completed =
        model_delete_job_.take_result();
    if (!completed) return false;
    const bool succeeded = completed->success;
    finish_model_delete(std::move(*completed));
    active_delete_source_.clear();
    return succeeded;
}

void EditorProjectPanel::draw_model_import_progress() {
    const ModelImportJobState state = model_import_job_.state();
    if (!model_import_job_.busy()) {
        if (!last_import_status_.empty())
            ImGui::TextDisabled("%s", last_import_status_.c_str());
        return;
    }

    float progress = 0.1f;
    if (state == ModelImportJobState::Importing) progress = 0.45f;
    if (state == ModelImportJobState::CancelRequested) progress = 0.45f;
    if (state == ModelImportJobState::Committing) progress = 0.85f;
    const std::string label =
        std::string(model_import_job_state_name(state)) + "##ModelImport";
    ImGui::ProgressBar(progress, ImVec2(-72.0f, 0.0f), label.c_str());
    if (state != ModelImportJobState::Committing &&
        state != ModelImportJobState::CancelRequested) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Cancel")) {
            pending_external_imports_.clear();
            model_import_job_.request_cancel();
        }
    }
    ImGui::TextDisabled(
        "%s", nexus::core::path_to_utf8(active_import_source_.filename()).c_str());
}

void EditorProjectPanel::draw_model_delete_progress() {
    const ModelDeleteJobState state = model_delete_job_.state();
    if (delete_ui_state_ == ModelDeleteUiState::Idle) return;
    const char* label = "Idle";
    float progress = 0.0f;
    switch (delete_ui_state_) {
    case ModelDeleteUiState::RuntimeDetached:
        label = "RuntimeDetached"; progress = 0.15f; break;
    case ModelDeleteUiState::DeletingFiles:
        label = "DeletingFiles"; progress = 0.45f; break;
    case ModelDeleteUiState::CommittingRegistry:
        label = "CommittingRegistry"; progress = 0.72f; break;
    case ModelDeleteUiState::CleaningRuntimeResources:
        label = "CleaningRuntimeResources"; progress = 0.9f; break;
    case ModelDeleteUiState::Completed:
        label = "Completed"; progress = 1.0f; break;
    case ModelDeleteUiState::Failed:
        label = "Failed"; progress = 1.0f; break;
    default: break;
    }
    const std::string progress_label =
        std::string(label) + "##ModelDelete";
    ImGui::ProgressBar(progress, ImVec2(-1.0f, 0.0f),
        progress_label.c_str());
    ImGui::TextDisabled("%s",
        delete_ui_source_.filename().string().c_str());
    if (delete_ui_state_ == ModelDeleteUiState::Failed) {
        ImGui::TextWrapped("Delete failed: %s", delete_ui_error_.c_str());
        if (ImGui::SmallButton("Retry Delete"))
            retry_failed_model_delete();
        ImGui::SameLine();
        if (ImGui::SmallButton("Rebuild Registry"))
            rebuild_registries();
    } else if (delete_ui_state_ == ModelDeleteUiState::Completed &&
               ++delete_ui_settle_frames_ > 180) {
        delete_ui_state_ = ModelDeleteUiState::Idle;
        delete_ui_settle_frames_ = 0;
    } else if (delete_ui_state_ ==
                   ModelDeleteUiState::CleaningRuntimeResources &&
               ++delete_ui_settle_frames_ > 30) {
        delete_ui_state_ = ModelDeleteUiState::Completed;
        delete_ui_settle_frames_ = 0;
    }
    (void)state;
}

void EditorProjectPanel::retry_failed_model_delete() {
    if (delete_ui_source_.empty() || model_delete_job_.busy()) return;
    ModelDeleteJobRequest request;
    request.source_path = delete_ui_source_;
    request.artifact_root = project_context_.artifact_root();
    request.registry_path = project_context_.artifact_registry_path();
    std::string error;
    if (!model_delete_job_.start(std::move(request), &error)) {
        delete_ui_error_ = error;
        return;
    }
    active_delete_source_ = delete_ui_source_;
    delete_ui_error_.clear();
    delete_ui_state_ = ModelDeleteUiState::DeletingFiles;
}

void EditorProjectPanel::rebuild_registries() {
    if (!asset_manager_) return;
    asset_manager_->reload_material_assets();
    directory_cache_.request_full_rebuild();
    registry_refresh_started_at_ = std::chrono::steady_clock::now();
    NEXUS_INFO("Registry rebuild requested after failed Model deletion");
}

std::vector<nexus::editor::EditorTaskViewModel>
EditorProjectPanel::background_tasks() const {
    using namespace nexus::editor;
    const auto now = std::chrono::steady_clock::now();
    std::vector<EditorTaskViewModel> tasks;
    if (script_source_monitor_.checking() && !project_closing_)
        tasks.push_back({"project:script-source-check", EditorTaskType::ScriptCompilation, {},
            "Detecting C# changes / validating sources", EditorTaskState::Running, 0, 0, {}, false, false});
    if (auto script_task = script_compilation_service_->task_view())
        tasks.push_back(std::move(*script_task));
    else if (closing_script_task_)
        tasks.push_back(*closing_script_task_);
    if (model_import_job_.busy()) {
        const ModelImportJobState state = model_import_job_.state();
        float progress = state == ModelImportJobState::Committing ? 0.85f
            : state == ModelImportJobState::Queued ? 0.1f : 0.45f;
        EditorTaskState view_state = state == ModelImportJobState::Queued
            ? EditorTaskState::Queued
            : state == ModelImportJobState::CancelRequested
                ? EditorTaskState::CancelRequested
                : EditorTaskState::Running;
        tasks.push_back({
            "project:model-import",
            active_import_reimport_ ? EditorTaskType::ModelReimport
                                    : EditorTaskType::ModelImport,
            {},
            nexus::core::path_to_utf8(active_import_source_.filename()),
            view_state,
            progress,
            import_started_at_ == std::chrono::steady_clock::time_point{}
                ? 0.0
                : std::chrono::duration<double>(now - import_started_at_).count(),
            {},
            state != ModelImportJobState::Committing &&
                state != ModelImportJobState::CancelRequested});
    }
    if (delete_ui_state_ != ModelDeleteUiState::Idle &&
        delete_ui_state_ != ModelDeleteUiState::Completed) {
        float progress = 0.0f;
        EditorTaskState state = EditorTaskState::Running;
        switch (delete_ui_state_) {
        case ModelDeleteUiState::RuntimeDetached: progress = 0.15f; break;
        case ModelDeleteUiState::DeletingFiles: progress = 0.45f; break;
        case ModelDeleteUiState::CommittingRegistry: progress = 0.72f; break;
        case ModelDeleteUiState::CleaningRuntimeResources: progress = 0.9f; break;
        case ModelDeleteUiState::Failed:
            progress = 1.0f; state = EditorTaskState::Failed; break;
        default: break;
        }
        tasks.push_back({
            "project:model-delete", EditorTaskType::ModelDelete,
            delete_ui_model_uuid_, delete_ui_source_.filename().string(),
            state, progress,
            delete_click_time_ == std::chrono::steady_clock::time_point{}
                ? 0.0
                : std::chrono::duration<double>(now - delete_click_time_).count(),
            delete_ui_error_, false});
    }
    if (directory_cache_.rebuilding()) {
        tasks.push_back({
            "project:registry-refresh", EditorTaskType::RegistryRefresh,
            {}, "Project Registry", EditorTaskState::Running, 0.5f,
            registry_refresh_started_at_ ==
                    std::chrono::steady_clock::time_point{}
                ? 0.0
                : std::chrono::duration<double>(
                      now - registry_refresh_started_at_).count(),
            {}, false});
        tasks.back().progress_known = false;
    }
    return tasks;
}

nexus::editor::ScriptCompilationSnapshot
EditorProjectPanel::script_compilation_snapshot() const {
    return script_compilation_service_->script_compilation_snapshot();
}

nexus::editor::ScriptCompileJobState
EditorProjectPanel::script_compile_state() const {
    return script_compilation_service_->state();
}

void EditorProjectPanel::configure_script_refresh(const std::filesystem::path& script_core) {
    script_source_monitor_.configure(project_context_, script_core);
    script_play_check_started_ = false; script_refresh_focused_ = false; script_refresh_playing_ = false;
}

void EditorProjectPanel::update_script_refresh(bool window_focused, bool playing) {
    if (project_closing_) return;
    if ((window_focused && !script_refresh_focused_) || (!playing && script_refresh_playing_)) {
        script_source_monitor_.request_check(); script_play_check_started_ = false;
    }
    script_refresh_focused_ = window_focused; script_refresh_playing_ = playing;
    script_compilation_service_->set_runtime_active(playing);
    auto events = script_source_monitor_.update(script_compilation_snapshot());
    if (!events.empty()) {
        // Invalidate immediately, before the queue's grace/debounce expires.
        script_compilation_service_->request_compile();
        script_play_check_started_ = false;
        for (auto& event : events) submit_asset_event(std::move(event));
    }
    script_compilation_service_->set_source_events_pending(asset_event_queue_.pending_count() != 0);
}

bool EditorProjectPanel::scripts_ready_for_play(std::string& diagnostic) {
    const auto snapshot = script_compilation_snapshot();
    const auto state = script_compile_state();
    const auto readiness = nexus::editor::script_play_readiness(state, snapshot.latest_failed,
        asset_event_queue_.pending_count() != 0, script_source_monitor_.current(snapshot));
    if (readiness == nexus::editor::ScriptPlayReadiness::Failed) {
        diagnostic = "C# 编译失败，不能使用旧 DLL 进入 Play。请修复脚本并等待编译完成。"; return false;
    }
    if (readiness == nexus::editor::ScriptPlayReadiness::Compiling) {
        diagnostic = "脚本检测、编译或发布尚未完成，请稍后再次点击 Play。"; return false;
    }
    if (!script_play_check_started_) {
        script_source_monitor_.request_check(); script_play_check_started_ = true;
        diagnostic = "正在后台核对脚本源码与 DLL，请检查完成后再次点击 Play。"; return false;
    }
    if (readiness != nexus::editor::ScriptPlayReadiness::Ready) {
        diagnostic = "脚本一致性检查尚未通过，请等待自动编译完成后重试。 " + script_source_monitor_.error(); return false;
    }
    script_play_check_started_ = false;
    return true;
}

nexus::editor::ScriptCompilationFeedback EditorProjectPanel::script_feedback() const {
    const auto snapshot = script_compilation_snapshot();
    std::size_t errors = 0, warnings = 0;
    for (const auto& diagnostic : script_compile_diagnostics())
        diagnostic.severity == "Warning" ? ++warnings : ++errors;
    auto result = nexus::editor::script_compilation_feedback(script_compile_state(),
        script_compilation_service_->waiting_for_stop(), script_source_monitor_.checking(),
        script_play_check_started_, script_source_monitor_.current(snapshot), snapshot.latest_failed, errors, warnings);
    const auto task = script_compilation_service_->task_view();
    result.elapsed_seconds = result.busy && task
        ? task->elapsed_seconds
        : script_compilation_service_->metrics().compile_ms / 1000.0;
    result.detail = snapshot.latest_failed ? snapshot.latest_diagnostic : script_source_monitor_.error();
    return result;
}

const std::vector<nexus::editor::ScriptCompileDiagnostic>&
EditorProjectPanel::script_compile_diagnostics() const {
    return script_compilation_service_->diagnostics();
}

const nexus::assets::AssetRegistry*
EditorProjectPanel::asset_registry() const {
    return asset_manager_ ? &asset_manager_->asset_registry() : nullptr;
}

nexus::core::PlatformShellResult EditorProjectPanel::open_script_source(
    const std::string& asset_uuid,
    const std::filesystem::path& diagnostic_path) const {
    std::filesystem::path path = diagnostic_path;
    if (path.empty() && asset_manager_) {
        if (const auto* entry =
                asset_manager_->asset_registry().find_by_uuid(asset_uuid))
            path = project_context_.assets_root / entry->relative_path;
    }
    if (path.is_relative()) path = project_context_.project_root / path;
    path = std::filesystem::absolute(path).lexically_normal();
    return platform_shell_.open_file(path);
}

void EditorProjectPanel::cancel_background_task(
    const std::string& task_id) {
    if (task_id == "project:model-import" && model_import_job_.busy()) {
        pending_external_imports_.clear();
        model_import_job_.request_cancel();
    }
    if (task_id == "project:script-compilation")
        script_compilation_service_->request_cancel();
}

void EditorProjectPanel::locate_asset(const std::string& asset_uuid) {
    if (!asset_manager_ || asset_uuid.empty()) return;
    const nexus::assets::AssetRegistryEntry* entry =
        asset_manager_->asset_registry().find_by_uuid(asset_uuid);
    if (!entry || entry->missing) {
        NEXUS_WARN("Cannot locate Project Asset uuid='{}'", asset_uuid);
        return;
    }
    selected_asset_path_ = root_path_ / entry->relative_path;
    selected_material_.reset();
    state_.navigate(selected_asset_path_.parent_path());
    record_asset_selection(selected_asset_path_);
    if (entry->type == nexus::assets::AssetType::Material)
        select_material(selected_asset_path_);
}

void EditorProjectPanel::finish_model_import(
    ModelImportJobResult background_result) {
    nexus::assets::ModelImportServiceResult& result =
        background_result.import;
    if (!result.project_source_path.empty() &&
        !path_is_inside_root(root_path_,result.project_source_path)) {
        NEXUS_WARN("Discarding Model import result from another Project: {}",
            nexus::core::path_to_utf8(result.project_source_path));
        return;
    }
    if (background_result.skipped_unchanged) {
        last_import_status_ = "Up to date";
        selected_asset_path_ = result.project_source_path;
        selected_material_.reset();
        record_asset_selection(selected_asset_path_);
        NEXUS_INFO(
            "Model Reimport skipped: '{}' is up to date ({})",
            result.project_source_path.string(),
            background_result.error);
        return;
    }
    for (const nexus::assets::ImportMessage& message :
         result.import_result.messages) {
        if (message.severity == nexus::assets::ImportSeverity::Error) {
            NEXUS_ERROR("{}: {}", message.code, message.message);
        } else if (message.severity == nexus::assets::ImportSeverity::Warning) {
            NEXUS_WARN("{}: {}", message.code, message.message);
        } else {
            NEXUS_INFO("{}: {}", message.code, message.message);
        }
    }
    if (background_result.canceled) {
        last_import_status_ = "Canceled";
        directory_cache_.request_full_rebuild();
        NEXUS_WARN(
            "Model import canceled: '{}'",
            active_import_source_.string());
        return;
    }
    if (!background_result.success) {
        last_import_status_ = "Failed";
        directory_cache_.request_full_rebuild();
        NEXUS_ERROR(
            "Model import failed: '{}': {}",
            nexus::core::path_to_utf8(active_import_source_),
            background_result.error.empty()
                ? "Unknown import error"
                : background_result.error);
        return;
    }

    const auto& statistics = result.import_result.statistics;
    const double service_milliseconds =
        background_result.import_service_milliseconds;
    NEXUS_INFO(
        "Model Import Baseline [CPU]: source='{}' size={} bytes, "
        "nodes={}, meshes={}, submeshes={}, vertices={}, indices={}, "
        "materials={}, textures={}, chunks={}, lods={}, meshlets={}, "
        "AssimpParse={:.2f} ms, "
        "CpuConvert={:.2f} ms, ImportServiceTotal={:.2f} ms",
        result.project_source_path.string(),
        statistics.source_file_bytes,
        statistics.node_count,
        statistics.mesh_count,
        statistics.submesh_count,
        statistics.vertex_count,
        statistics.index_count,
        statistics.material_count,
        statistics.texture_count,
        statistics.chunk_count,
        statistics.lod_count,
        statistics.meshlet_count,
        statistics.parse_milliseconds,
        statistics.convert_milliseconds,
        service_milliseconds);
    const nexus::assets::ModelImportCommitResult& commit_result =
        background_result.commit;
    if (background_result.dependencies_only) {
        NEXUS_INFO(
            "Incremental Model Reimport: Mesh and Model Artifacts reused; "
            "Material/Texture outputs refreshed");
    }
    NEXUS_INFO(
        "Model .meta committed: '{}' source_uuid='{}'",
        nexus::assets::model_meta_path(
            result.project_source_path).string(),
        commit_result.source_meta.source_uuid);
    NEXUS_INFO(
        "Model import transaction committed: {} Artifacts; persistent "
        "Registry updated",
        commit_result.artifact_count);
    NEXUS_INFO(
        "Model Import Baseline [Artifact]: count={}, size={} bytes, "
        "Write={:.2f} ms, LightweightVerify={:.2f} ms, Publish={:.2f} ms, "
        "Registry={:.2f} ms, TransactionTotal={:.2f} ms, "
        "EndToEnd={:.2f} ms",
        commit_result.artifact_count,
        commit_result.artifact_bytes,
        commit_result.write_milliseconds,
        commit_result.verify_milliseconds,
        commit_result.publish_milliseconds,
        commit_result.registry_milliseconds,
        commit_result.total_milliseconds,
        service_milliseconds + commit_result.total_milliseconds);

    selected_asset_path_ = result.project_source_path;
    selected_material_.reset();
    record_asset_selection(selected_asset_path_);
    pending_import_commits_[
        event_result_key(result.project_source_path)] =
        commit_result.source_meta;
    submit_asset_event({
        ProjectAssetEventType::ImportCompleted,
        result.project_source_path,
        {},
        commit_result.source_meta.source_uuid});
    last_import_status_ = "Completed";
    NEXUS_INFO(
        "Model imported: '{}' ({} meshes, {} materials, {} nodes)",
        result.project_source_path.string(),
        result.import_result.meshes.size(),
        result.import_result.materials.size(),
        result.import_result.model
            ? result.import_result.model->nodes.size()
            : 0);
}

void EditorProjectPanel::finish_model_delete(
    ModelDeleteJobResult result) {
    if (!result.success) {
        const std::filesystem::path path = result.source_path;
        pending_delete_commits_[event_result_key(path)] =
            std::move(result);
        submit_asset_event({
            ProjectAssetEventType::DeleteFailed,
            path});
        NEXUS_ERROR(
            "Cannot delete Model Asset '{}': {}",
            path.string(),
            pending_delete_commits_[event_result_key(path)].error.empty()
                ? "Unknown delete error"
                : pending_delete_commits_[event_result_key(path)].error);
        delete_ui_state_ = ModelDeleteUiState::Failed;
        delete_ui_source_ = path;
        delete_ui_error_ =
            pending_delete_commits_[event_result_key(path)].error.empty()
                ? "Unknown delete error"
                : pending_delete_commits_[event_result_key(path)].error;
        return;
    }

    delete_ui_state_ = ModelDeleteUiState::CommittingRegistry;
    delete_ui_source_uuid_ = result.deletion.source_uuid;
    delete_ui_model_uuid_ = result.deletion.model_artifact_uuid;
    const std::filesystem::path path = result.source_path;
    const std::string source_uuid = result.deletion.source_uuid;
    pending_delete_commits_[event_result_key(path)] =
        std::move(result);
    submit_asset_event({
        ProjectAssetEventType::DeleteCompleted,
        path,
        {},
        source_uuid});
}

bool EditorProjectPanel::process_asset_events() {
    bool changed = false;
    const auto record_processed = [this](const ProjectAssetEvent& event) {
        processed_asset_events_.push_back(event);
        script_compilation_service_->notify_asset_event(event);
    };
    for (ProjectAssetEvent& event :
         asset_event_queue_.drain_ready(
             32, std::chrono::milliseconds(2))) {
        std::string error;
        if(asset_manager_ && event.guid_hint.empty()) {
            const auto relative=event.path.lexically_normal().lexically_relative(root_path_.lexically_normal());
            if(const auto* source=asset_manager_->asset_registry().find_by_path(relative))event.guid_hint=source->handle.uuid;
        }
        switch (event.type) {
        case ProjectAssetEventType::Created:
        case ProjectAssetEventType::Modified:
            if (event.type == ProjectAssetEventType::Created) {
                const auto pending = pending_prefab_creation_commits_.find(
                    event_result_key(event.path));
                if (pending != pending_prefab_creation_commits_.end()) {
                    auto result = nexus::editor::PrefabCreationProjectUpdater::commit_created(
                        std::move(pending->second), event, asset_manager_, directory_cache_);
                    if (result.status == nexus::assets::PrefabCreationStatus::RegistryCommitFailed) {
                        NEXUS_WARN("Prefab saved but Registry commit failed: path='{}' {}",
                            result.final_path.string(), result.diagnostic);
                    } else {
                        refresh_asset_selection_identity(event.path);
                        select_asset(event.path);
                    }
                    completed_prefab_creations_.push_back(std::move(result));
                    pending_prefab_creation_commits_.erase(pending);
                    changed = true;
                    record_processed(event);
                    break;
                }
            }
            directory_cache_.insert(event.path);
            directory_cache_.notify_content_changed(event.path.parent_path());
            directory_cache_.mark_dirty(event.path.parent_path());
            if (asset_manager_ &&
                !asset_manager_->
                    apply_project_asset_created_or_modified(
                        event.path, &error)) {
                NEXUS_WARN(
                    "Project Asset event commit failed: path='{}' {}",
                    event.path.string(), error);
            }
            refresh_asset_selection_identity(event.path);
            changed = true;
            if(asset_manager_ && event.guid_hint.empty()) {
                const auto relative=event.path.lexically_normal().lexically_relative(root_path_.lexically_normal());
                if(const auto* source=asset_manager_->asset_registry().find_by_path(relative))event.guid_hint=source->handle.uuid;
            }
            record_processed(event);
            break;
        case ProjectAssetEventType::Deleted: {
            std::error_code filesystem_error;
            if (std::filesystem::exists(
                    event.path, filesystem_error)) {
                directory_cache_.insert(event.path);
                if (asset_manager_)
                    asset_manager_->
                        apply_project_asset_created_or_modified(
                            event.path, &error);
                break;
            }
            directory_cache_.remove(event.path);
            remove_deleted_asset_selection(event.path);
            directory_cache_.mark_dirty(event.path.parent_path());
            if (asset_manager_)
                asset_manager_->apply_project_asset_deleted(event.path);
            changed = true;
            record_processed(event);
            break;
        }
        case ProjectAssetEventType::Moved:
            directory_cache_.move(event.path, event.destination);
            {
                const auto source = event.path.lexically_normal().generic_string();
                const auto destination = event.destination.lexically_normal().generic_string();
                const auto selected_path = selected_asset_path_.lexically_normal().generic_string();
                if (selected_path == source || selected_path.starts_with(source + "/"))
                    selected_asset_path_ = std::filesystem::path(destination + selected_path.substr(source.size()));
                std::vector<std::pair<std::string, ProjectAssetIdentity>> moved_selection;
                for (auto it = selected_asset_identities_by_path_.begin(); it != selected_asset_identities_by_path_.end();) {
                    if (it->first == source || it->first.starts_with(source + "/")) {
                        moved_selection.emplace_back(destination + it->first.substr(source.size()), it->second);
                        it = selected_asset_identities_by_path_.erase(it);
                    } else ++it;
                }
                for (auto& [path, id] : moved_selection) {
                    if (id.kind == ProjectAssetIdentity::Kind::RelativePath) {
                        if (auto replacement = ProjectPanelState::identity(root_path_, std::filesystem::path(path))) {
                            for (auto& selected : state_.selected_assets) if (selected == id) selected = *replacement;
                            if (state_.selection_anchor == id) state_.selection_anchor = *replacement;
                            if (state_.primary_asset == id) state_.primary_asset = *replacement;
                            id = *replacement;
                        }
                    }
                    selected_asset_identities_by_path_[path] = std::move(id);
                }
            }
            if (asset_manager_ && !std::filesystem::is_directory(event.destination) &&
                !asset_manager_->apply_project_asset_moved(
                    event.path, event.destination, &error)) {
                NEXUS_WARN(
                    "Project Asset move event commit failed: '{}' -> "
                    "'{}': {}",
                    event.path.string(),
                    event.destination.string(),
                    error);
            }
            changed = true;
            record_processed(event);
            break;
        case ProjectAssetEventType::MetaDeleted: {
            std::error_code filesystem_error;
            if (!std::filesystem::exists(
                    event.path, filesystem_error)) {
                directory_cache_.remove(event.path);
                directory_cache_.mark_dirty(
                    event.path.parent_path());
                NEXUS_WARN(
                    "Project Asset metadata missing after grace: '{}'",
                    event.path.string());
                if (asset_manager_) {
                    std::filesystem::path owner = event.path;
                    owner.replace_extension();
                    const auto relative = owner.lexically_normal().lexically_relative(
                        root_path_.lexically_normal());
                    if (const auto* source =
                            asset_manager_->asset_registry().find_by_path(relative))
                        event.guid_hint = source->handle.uuid;
                    asset_manager_->apply_project_asset_deleted(owner);
                }
                changed = true;
                record_processed(event);
            }
            break;
        }
        case ProjectAssetEventType::ImportCompleted: {
            const auto found = pending_import_commits_.find(
                event_result_key(event.path));
            if (found == pending_import_commits_.end()) break;
            if (asset_manager_ &&
                !asset_manager_->apply_model_import_completed(
                    found->second, &error)) {
                NEXUS_ERROR(
                    "Model import Registry commit failed: '{}': {}",
                    event.path.string(), error);
            }
            directory_cache_.insert(event.path);
            directory_cache_.insert(
                nexus::assets::model_meta_path(event.path));
            directory_cache_.notify_content_changed(event.path.parent_path());
            refresh_asset_selection_identity(event.path);
            directory_cache_.mark_dirty(event.path.parent_path());
            directory_cache_.mark_dirty(root_path_ / "textures");
            pending_import_commits_.erase(found);
            changed = true;
            break;
        }
        case ProjectAssetEventType::DeleteCompleted: {
            // Keep the registry-commit phase visible for at least one frame.
            if (delete_ui_state_ ==
                    ModelDeleteUiState::CommittingRegistry &&
                delete_ui_settle_frames_++ == 0) {
                submit_asset_event(event);
                break;
            }
            const auto found = pending_delete_commits_.find(
                event_result_key(event.path));
            if (found == pending_delete_commits_.end()) break;
            if (asset_manager_) {
                asset_manager_->apply_model_delete_result(
                    event.path, found->second.deletion);
            }
            const ModelDeleteJobResult& delete_result = found->second;
            NEXUS_WARN(
                "Model Delete Summary: source_uuid='{}' model_uuid='{}' "
                "artifacts={} runtimeDetach={:.2f} ms "
                "fileDelete={:.2f} ms registryCommit={:.2f} ms "
                "cleanupQueued={} cleanupQueuedBytes={}",
                delete_result.deletion.source_uuid,
                delete_result.deletion.model_artifact_uuid,
                delete_result.deletion.deleted_artifact_uuids.size(),
                delete_runtime_detach_milliseconds_,
                delete_result.deletion.file_delete_milliseconds,
                delete_result.deletion.registry_commit_milliseconds,
                delete_cleanup_queued_,
                delete_cleanup_queued_bytes_);
            NEXUS_INFO(
                "MODEL_DELETE_PERF DeleteClickToRuntimeDetach={:.3f} ms "
                "RuntimeDetachToSceneClean={:.3f} ms "
                "FileDeleteJobMs={:.3f} RegistryCommitMs={:.3f} "
                "CleanupQueuedBytes={} source_uuid='{}' model_uuid='{}'",
                delete_click_to_runtime_detach_milliseconds_,
                delete_runtime_detach_milliseconds_,
                delete_result.deletion.file_delete_milliseconds,
                delete_result.deletion.registry_commit_milliseconds,
                delete_cleanup_queued_bytes_,
                delete_result.deletion.source_uuid,
                delete_result.deletion.model_artifact_uuid);
            directory_cache_.remove(event.path);
            directory_cache_.remove(
                nexus::assets::model_meta_path(event.path));
            directory_cache_.mark_dirty(event.path.parent_path());
            pending_delete_commits_.erase(found);
            remove_deleted_asset_selection(event.path);
            delete_ui_state_ =
                ModelDeleteUiState::CleaningRuntimeResources;
            delete_ui_settle_frames_ = 0;
            changed = true;
            break;
        }
        case ProjectAssetEventType::DeleteFailed: {
            const auto found = pending_delete_commits_.find(
                event_result_key(event.path));
            directory_cache_.insert(event.path);
            directory_cache_.mark_dirty(event.path.parent_path());
            if (found != pending_delete_commits_.end())
                pending_delete_commits_.erase(found);
            delete_ui_state_ = ModelDeleteUiState::Failed;
            changed = true;
            break;
        }
        }
    }
    if (changed) reload_selected_material();
    return changed;
}

void EditorProjectPanel::clean_unused_artifacts() {
    nexus::assets::PersistentArtifactRegistry registry;
    const std::filesystem::path registry_path =
        project_context_.artifact_registry_path();
    std::string error;
    if (!registry.load(registry_path, &error) ||
        !registry.repair_from_disk(
            root_path_, project_context_.artifact_root(), &error)) {
        NEXUS_ERROR("Cannot inspect unused Artifacts: {}", error);
        return;
    }
    std::vector<std::filesystem::path> removed_paths;
    const size_t removed = registry.clean_unused(
        project_context_.artifact_root(), &removed_paths);
    if (!registry.save(registry_path, &error)) {
        NEXUS_ERROR("Cannot save cleaned Artifact Registry: {}", error);
        return;
    }
    for (const auto& path : removed_paths)
        NEXUS_INFO("Unused Artifact removed: '{}'", path.string());
    NEXUS_INFO("Clean Unused Artifacts completed: {} entries removed",
        removed);
    if (asset_manager_) asset_manager_->reload_material_assets();
}

bool EditorProjectPanel::move_model_asset(
    const std::filesystem::path& source,
    const std::filesystem::path& destination,
    std::string* error) {
    if (!path_is_inside_root(root_path_, source) ||
        !path_is_inside_root(root_path_, destination.parent_path())) {
        if (error) *error = "Model move must remain inside the asset root";
        return false;
    }
    const std::filesystem::path old_meta =
        nexus::assets::model_meta_path(source);
    const std::filesystem::path new_meta =
        nexus::assets::model_meta_path(destination);
    const std::filesystem::path old_dependency_root =
        nexus::assets::project_model_texture_dependency_root(
            source);
    const std::filesystem::path new_dependency_root =
        nexus::assets::project_model_texture_dependency_root(
            destination);
    nexus::assets::ModelSourceMeta meta;
    if (!nexus::assets::load_model_source_meta(old_meta, meta, error))
        return false;
    std::error_code filesystem_error;
    if (std::filesystem::exists(destination, filesystem_error) ||
        std::filesystem::exists(new_meta, filesystem_error) ||
        (std::filesystem::exists(
             old_dependency_root, filesystem_error) &&
         std::filesystem::exists(
             new_dependency_root, filesystem_error))) {
        if (error) *error = "Destination Model or .meta already exists";
        return false;
    }
    std::filesystem::create_directories(
        destination.parent_path(), filesystem_error);
    std::filesystem::rename(source, destination, filesystem_error);
    if (filesystem_error) {
        if (error) *error = filesystem_error.message();
        return false;
    }
    std::filesystem::rename(old_meta, new_meta, filesystem_error);
    if (filesystem_error) {
        std::error_code rollback_error;
        std::filesystem::rename(destination, source, rollback_error);
        if (error) *error = "Cannot move Model .meta: " +
            filesystem_error.message();
        return false;
    }
    bool dependency_root_moved = false;
    if (std::filesystem::exists(
            old_dependency_root, filesystem_error)) {
        filesystem_error.clear();
        std::filesystem::rename(
            old_dependency_root,
            new_dependency_root,
            filesystem_error);
        if (filesystem_error) {
            std::error_code rollback_error;
            std::filesystem::rename(
                new_meta, old_meta, rollback_error);
            rollback_error.clear();
            std::filesystem::rename(
                destination, source, rollback_error);
            if (error) *error =
                "Cannot move Model texture dependencies: " +
                filesystem_error.message();
            return false;
        }
        dependency_root_moved = true;
    }

    const std::filesystem::path previous_source_path = meta.source_path;
    const std::vector<nexus::assets::ModelDependencyHash>
        previous_dependencies = meta.dependencies;
    meta.source_path = destination.lexically_normal();
    if (dependency_root_moved) {
        for (auto& dependency : meta.dependencies) {
            const std::filesystem::path old_absolute =
                (source.parent_path() /
                    dependency.path).lexically_normal();
            const std::filesystem::path relative =
                old_absolute.lexically_relative(
                    old_dependency_root);
            if (relative.empty() ||
                (!relative.empty() &&
                 *relative.begin() == ".."))
                continue;
            dependency.path =
                (new_dependency_root / relative).
                    lexically_relative(
                        destination.parent_path());
        }
    }
    std::string update_error;
    nexus::assets::PersistentArtifactRegistry registry;
    const std::filesystem::path registry_path =
        project_context_.artifact_registry_path();
    if (!nexus::assets::save_model_source_meta(
            meta, new_meta, &update_error) ||
        !registry.load(registry_path, &update_error)) {
        goto rollback;
    }
    registry.update_source_path(meta.source_uuid, destination);
    if (!registry.save(registry_path, &update_error))
        goto rollback;
    NEXUS_INFO(
        "Model Asset moved with .meta: '{}' -> '{}' source_uuid='{}'",
        source.string(), destination.string(), meta.source_uuid);
    return true;

rollback:
    meta.source_path = previous_source_path;
    meta.dependencies = previous_dependencies;
    nexus::assets::save_model_source_meta(meta, new_meta, nullptr);
    if (dependency_root_moved) {
        filesystem_error.clear();
        std::filesystem::rename(
            new_dependency_root,
            old_dependency_root,
            filesystem_error);
    }
    std::filesystem::rename(new_meta, old_meta, filesystem_error);
    filesystem_error.clear();
    std::filesystem::rename(destination, source, filesystem_error);
    if (error) *error = update_error;
    return false;
}

void EditorProjectPanel::select_material(const std::filesystem::path& path, bool additive, bool update_selection) {
    MaterialAsset asset{};
    std::string load_error;
    if (!MaterialAssetSerializer::load(path, asset, &load_error)) {
        NEXUS_ERROR("Failed to load Material asset '{}': {}", path.string(), load_error);
        if (update_selection) clear_selection();
        else { selected_material_.reset(); selected_asset_path_ = path; }
        return;
    }

    selected_asset_path_ = path;
    selected_material_ = std::move(asset);
    if (update_selection) record_asset_selection(path, additive);
    NEXUS_INFO("Material asset selected: '{}'", path.string());
}

void EditorProjectPanel::reload_selected_material() {
    if (!selected_material_) {
        if (!selected_asset_path_.empty()) {
            std::error_code error;
            if (!std::filesystem::exists(selected_asset_path_, error))
                selected_asset_path_.clear();
        }
        return;
    }

    if (asset_manager_ && selected_material_ &&
        selected_material_->handle.valid()) {
        const auto moved_path = asset_manager_->asset_registry().relative_path_for_uuid(
            selected_material_->handle.uuid);
        if (!moved_path) {
            clear_selection();
            return;
        }
        selected_asset_path_ = root_path_ / *moved_path;
    }

    std::error_code error;
    if (!std::filesystem::exists(selected_asset_path_, error) || error) {
        clear_selection();
        return;
    }

    const std::filesystem::path path = selected_asset_path_;
    select_material(path, false, false);
}

void EditorProjectPanel::invalidate_directory_cache(
    const std::filesystem::path& directory) {
    if (directory.empty()) return;
    directory_cache_.mark_dirty(directory);
}

void EditorProjectPanel::draw_directory_tree(const std::filesystem::path& path) {
    for (const ProjectDirectoryCache::Entry& entry :
         directory_cache_.entries(path)) {
        if (!entry.directory) continue;
        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding;
        const auto& children = directory_cache_.entries(entry.path);
        const bool has_children = std::any_of(children.begin(), children.end(), [](const auto& child) { return child.directory; });
        if (!has_children && directory_cache_.generation(entry.path) != 0)
            flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        if (entry.path == state_.current_directory) flags |= ImGuiTreeNodeFlags_Selected;
        const bool open = ImGui::TreeNodeEx(entry.path.string().c_str(), flags,
            "%s", nexus::core::path_to_utf8(entry.path.filename()).c_str());
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) state_.navigate(entry.path);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup)) {
            context_item_path_ = entry.path;
            state_.navigate(entry.path); context_popup_requested_ = true;
        }
        if (entry.path == state_.current_directory && ImGui::IsWindowFocused() &&
            !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() && !file_operation_busy()) {
            if (ImGui::IsKeyPressed(ImGuiKey_F2)) request_folder_rename(entry.path);
            if (ImGui::IsKeyPressed(ImGuiKey_Delete)) delete_candidate_path_ = entry.path;
        }
        if (!file_operation_busy() && !model_import_job_.busy() && !model_delete_job_.busy()) accept_material_drop(entry.path);
        if (open && !(flags & ImGuiTreeNodeFlags_NoTreePushOnOpen)) { draw_directory_tree(entry.path); ImGui::TreePop(); }
    }
}

void EditorProjectPanel::draw_asset_grid() {
    if (directory_cache_.generation(state_.current_directory) == 0 && !directory_cache_.rebuilding())
        directory_cache_.mark_dirty(state_.current_directory);
    const auto& items = display_list_.query(directory_cache_, root_path_, state_.current_directory,
        state_.search_text, [this](const auto& path) {
            if (asset_manager_) {
                if (const auto* asset = asset_manager_->asset_registry().find_by_path(path.lexically_relative(root_path_)))
                    return asset->handle.uuid;
                if (is_model_source(path))
                    if (const auto uuid = asset_manager_->model_artifact_uuid_for_source(path)) return *uuid;
            }
            return std::string{};
        });
    if(ImGui::IsWindowFocused() && ImGui::GetIO().KeyCtrl && !ImGui::GetIO().WantTextInput &&
        !ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen("",ImGuiPopupFlags_AnyPopupId) &&
        ImGui::IsKeyPressed(ImGuiKey_A,false)) {
        state_.clear_selection();
        for(const auto& entry:items) state_.select(entry.identity,true);
        if(!items.empty()) {state_.primary_asset=items.front().identity;state_.selection_anchor=items.front().identity;}
        synchronize_asset_selection(items);
    }
    // Prepare layout independently of the current list presentation and preview queries.
    asset_grid_layout_ = EditorTheme::project_grid_layout(
        ImGui::GetContentRegionAvail().x, items.size(), ImGui::GetTextLineHeight(),float(state_.thumbnail_size));
    const auto build_start = std::chrono::steady_clock::now();
    grid_total_asset_count_ = items.size(); grid_visible_cell_count_ = 0;
    const auto origin = ImGui::GetCursorPos();
    const auto viewport_height = std::max(1.f, ImGui::GetWindowHeight() - 2 * ImGui::GetStyle().WindowPadding.y);
    const float grid_scroll = std::max(0.f, ImGui::GetScrollY() - origin.y);
    const auto range = asset_grid_layout_.visible_range(grid_scroll, viewport_height);
    if (std::abs(range.clamped_scroll - grid_scroll) > 0.5)
        ImGui::SetScrollY(static_cast<float>(range.clamped_scroll) + origin.y);
    bool hovered_cell = false;
    for (std::size_t index = range.first_item; index < range.end_item; ++index) {
        const auto position = asset_grid_layout_.position(index);
        if (!position) continue;
        ImGui::SetCursorPos(ImVec2(origin.x + static_cast<float>(position->x), origin.y + static_cast<float>(position->y)));
        if (!ImGui::IsRectVisible(ImVec2(static_cast<float>(asset_grid_layout_.cell_width),
            static_cast<float>(asset_grid_layout_.cell_height)))) continue;
        ++grid_visible_cell_count_;
        const auto cell_min = ImGui::GetCursorScreenPos();
        hovered_cell |= ImGui::IsMouseHoveringRect(cell_min, ImVec2(cell_min.x + float(asset_grid_layout_.cell_width),
            cell_min.y + float(asset_grid_layout_.cell_height)));
        draw_entry(items[index],items);
    }
    ImGui::SetCursorPos(origin);
    ImGui::Dummy(ImVec2(static_cast<float>(asset_grid_layout_.cell_width),
        static_cast<float>(asset_grid_layout_.total_content_height)));
    grid_build_ms_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now()-build_start).count();
    if (items.empty()) ImGui::TextDisabled("%s",nexus::editor::i18n::text(state_.search_text.empty()?"Empty folder":"No matching files"));
    if (!hovered_cell && ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        !ImGui::IsAnyItemActive()) clear_selection();
}

void EditorProjectPanel::synchronize_asset_selection(std::span<const ProjectDirectoryDisplayEntry> entries) {
    missing_selected_asset_path_.clear();
    std::erase_if(selected_asset_identities_by_path_,[this](const auto& item) {
        return std::find(state_.selected_assets.begin(),state_.selected_assets.end(),item.second) == state_.selected_assets.end();
    });
    for (const auto& entry : entries)
        if (std::find(state_.selected_assets.begin(),state_.selected_assets.end(),entry.identity) != state_.selected_assets.end())
            selected_asset_identities_by_path_[entry.path.lexically_normal().generic_string()] = entry.identity;
    if (!state_.primary_asset) { selected_asset_path_.clear(); selected_material_.reset(); return; }
    auto primary = std::find_if(entries.begin(),entries.end(),[this](const auto& entry) { return entry.identity == state_.primary_asset; });
    std::filesystem::path path;
    if (primary != entries.end()) {
        if (primary->directory) {
            selected_asset_path_.clear(); selected_material_.reset();
            state_.inspector_source = InspectorSelectionSource::GameObject;
            return;
        }
        path = primary->path;
    } else {
        for (const auto& [candidate,id] : selected_asset_identities_by_path_)
            if (id == state_.primary_asset) { path = candidate; break; }
    }
    if (path.empty()) { selected_asset_path_.clear(); selected_material_.reset(); return; }
    if (path == selected_asset_path_ && selected_material_) return;
    selected_asset_path_ = path; selected_material_.reset();
    if (path.extension() == MaterialAssetSerializer::kFileExtension ||
        path.extension() == ".nmat" || path.extension() == ".nmaterial") select_material(path,false,false);
}

void EditorProjectPanel::draw_entry(
    const ProjectDirectoryDisplayEntry& entry, std::span<const ProjectDirectoryDisplayEntry> entries) {
    const auto& path = entry.path;
    const auto& name = entry.name;
    const bool is_material = path.extension() == MaterialAssetSerializer::kFileExtension ||
        path.extension() == ".nmat" || path.extension() == ".nmaterial";
    const bool is_model = is_model_source(path);
    const bool is_scene = path.extension() == ".scene" || path.extension() == ".nscene";
    const bool is_prefab = path.extension() == ".prefab" || path.extension() == ".nprefab";
    const bool is_input_actions = path.extension() == ".input" || path.extension() == ".ninput";
    const bool is_script =
        nexus::assets::asset_type_from_extension(path.extension().string()) ==
        nexus::assets::AssetType::CSharpScript;
    const bool is_texture =
        nexus::assets::asset_type_from_extension(path.extension().string()) ==
        nexus::assets::AssetType::Texture;
    const auto& layout = asset_grid_layout_;
    const bool selected = std::find(state_.selected_assets.begin(), state_.selected_assets.end(),
        entry.identity) != state_.selected_assets.end();
    AssetCellInput cell;
    cell.list_view=state_.thumbnail_size<=24;
    cell.name = name;
    cell.display_name = entry.directory ? name : nexus::core::path_to_utf8(entry.path.stem());
    cell.relative_path = nexus::core::path_to_utf8(path.lexically_relative(project_context_.project_root));
    cell.selected = selected;
    cell.renaming = !rename_candidate_path_.empty() && rename_identity_ == entry.identity;
    using nexus::core::EditorAssetIcon;
    cell.icon = entry.directory ? EditorAssetIcon::Folder :
        nexus::core::editor_asset_icon_for_extension(nexus::core::path_to_utf8(path.extension()));
    cell.placeholder = nexus::core::editor_asset_icon(cell.icon).placeholder;
    if (cell.icon == EditorAssetIcon::Shader) {
        const auto ext = nexus::core::path_to_utf8(path.extension());
        if (ext == ".vert") cell.icon_image = "shader_vert";
        else if (ext == ".hlsl") cell.icon_image = "shader_hlsl";
        else if (ext == ".frag") cell.icon_image = "shader_frag";
    }
    if (!entry.directory && nexus::assets::asset_type_from_extension(path.extension().string()) == nexus::assets::AssetType::Texture)
        cell.placeholder = nexus::core::editor_asset_icon(EditorAssetIcon::Texture).placeholder;
    cell.state = entry.directory ? "Directory" :
        is_prefab ? "Prefab" : "Preview not requested";
    if (!entry.directory && !project_closing_ && asset_preview_query_) {
        const auto extent = asset_cell_preview_extent(layout.thumbnail_size);
        if (auto request = build_asset_preview_request(path,extent,extent,1)) {
            if (request->key.preview_type == nexus::editor::preview::AssetPreviewType::Texture) cell.placeholder = nexus::core::editor_asset_icon(EditorAssetIcon::Texture).placeholder;
            // draw_entry is only called after virtual-range and rectangle clipping.
            const auto cached = query_visible_asset_cell_preview(true,request,asset_preview_query_)
                .value_or(nexus::editor::preview::AssetPreviewQueryResult{});
            ++asset_preview_ui_stats_.visible_asset_count;
            ++asset_preview_ui_stats_.preview_requested;
            if (cached.state == nexus::editor::preview::AssetPreviewState::Ready) ++asset_preview_ui_stats_.preview_ready;
            if (cached.handle.valid()) ++asset_preview_ui_stats_.preview_cache_hit;
            if (cached.state == nexus::editor::preview::AssetPreviewState::Failed) ++asset_preview_ui_stats_.preview_failed;
            cell.state = nexus::editor::preview::asset_preview_state_name(cached.state);
            cell.failed = cached.state == nexus::editor::preview::AssetPreviewState::Failed;
            using PreviewState = nexus::editor::preview::AssetPreviewState;
            if (cached.state == PreviewState::Queued || cached.state == PreviewState::Preparing ||
                cached.state == PreviewState::ReadyForGpu || cached.state == PreviewState::Rendering)
                cell.placeholder = nexus::core::editor_asset_icon(EditorAssetIcon::Loading).placeholder;
            else if (cached.state == PreviewState::Cancelled) cell.placeholder = "Cancelled";
            else if (cached.state == PreviewState::Stale) cell.placeholder = "Stale";
            if (cell.failed) { cell.placeholder = nexus::core::editor_asset_icon(EditorAssetIcon::Error).placeholder; cell.state += ": " + cached.error.user_message; }
            if ((cached.state == nexus::editor::preview::AssetPreviewState::Ready || cached.showing_stale_preview) && asset_preview_texture_resolver_)
                cell.texture = static_cast<ImTextureID>(asset_preview_texture_resolver_(cached.handle));
            cell.image_width = float(cached.gpu_publication.width ? cached.gpu_publication.width : request->key.width);
            cell.image_height = float(cached.gpu_publication.height ? cached.gpu_publication.height : request->key.height);
            // Bounded per-project diagnostics, emitted only when a sampled state
            // changes. No per-frame Console or unbounded per-asset log table.
            const auto trace_key=request->key.project_uuid+":"+request->key.asset_uuid+":"+std::to_string(extent);
            const auto signature=std::to_string(cached.generation)+":"+cell.state+":"+
                std::to_string(cached.handle.id)+":"+std::to_string(cell.texture);
            auto previous=texture_chain_trace_signatures_.find(trace_key);
            if ((previous!=texture_chain_trace_signatures_.end() && previous->second!=signature) ||
                (previous==texture_chain_trace_signatures_.end() && texture_chain_trace_signatures_.size()<512)) {
                texture_chain_trace_signatures_[trace_key]=signature;
                NEXUS_TRACE("Project AssetCell Preview Type={} Project={} Asset={} ArtifactGeneration={} RequestGeneration={} "
                    "State={} Size={}x{} Ticket={} Timeline={} GpuComplete={} Published={} Handle={} ImGuiTexture={} DrawImage={} Path={}",
                    nexus::editor::preview::asset_preview_type_name(request->key.preview_type),request->key.project_uuid,
                    request->key.asset_uuid,request->key.artifact_generation,cached.generation,
                    nexus::editor::preview::asset_preview_state_name(cached.state),cell.image_width,cell.image_height,
                    cached.gpu_publication.ticket_id,cached.gpu_publication.timeline_target,cached.gpu_publication.upload_complete,
                    cached.gpu_publication.published,cached.handle.id,cell.texture,cell.texture!=0,cell.relative_path);
            }
        } else {
            cell.state = "No registered preview UUID; ordinary file placeholder.";
        }
    }
    ImGui::PushID(static_cast<int>(entry.identity.kind));
    ImGui::PushID(entry.identity.value.c_str());
    const auto cell_origin = ImGui::GetCursorPos();
    draw_asset_cell(cell,layout);
    if (!entry.directory) consume_external_file_drop({});
    const bool hovered = ImGui::IsItemHovered();
    const bool clicked = ProjectAssetInteractionController::accepts_release(hovered,
        ImGui::IsMouseReleased(ImGuiMouseButton_Left), ImGui::GetDragDropPayload() != nullptr,
        cell.renaming);
    auto open = ProjectAssetInteractionController::OpenAction::None;
    if (clicked) {
        const auto& io = ImGui::GetIO();
        open = asset_interactions_.release(state_,entries,entry.identity,io.KeyCtrl,io.KeyShift,
            ImGui::GetTime(),static_cast<std::uint64_t>(ImGui::GetFrameCount()));
        synchronize_asset_selection(entries);
    }
    if (open == ProjectAssetInteractionController::OpenAction::Directory) state_.navigate(path);
    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        asset_interactions_.context_target(state_,entries,entry.identity);
        synchronize_asset_selection(entries);
    }
    if (is_scene && open == ProjectAssetInteractionController::OpenAction::Asset) {
        pending_scene_open_ = path;
    }
    if (is_script && open == ProjectAssetInteractionController::OpenAction::Asset) {
        const auto result = platform_shell_.open_file(path.lexically_normal());
        if (!result.success) {
            NEXUS_ERROR("Cannot open C# Script '{}': {}{}{}",
                path.string(), result.message,
                result.underlying_error.empty() ? "" : " (",
                result.underlying_error.empty() ? "" : result.underlying_error + ")");
        }
    }
    if (is_input_actions && open == ProjectAssetInteractionController::OpenAction::Asset)
        pending_input_actions_open_ = path;

    using Operation = ProjectAssetInteractionController::Operation;
    const bool project_busy = project_closing_ || model_import_job_.busy() || model_delete_job_.busy() || file_operation_busy() || !batch_delete_queue_.empty();
    const auto permission = [&](Operation op, bool supported) {
        return asset_interactions_.can_operate(state_,entry.identity,op,supported,project_busy);
    };
    const auto begin_rename = [&] {
        if (entry.directory) { request_folder_rename(path); return; }
        rename_identity_ = entry.identity; rename_candidate_path_ = path;
        rename_focus_requested_ = true; rename_begin_frame_ = ImGui::GetFrameCount();
        std::snprintf(rename_buffer_.data(), rename_buffer_.size(), "%s",
            nexus::core::path_to_utf8(path.stem()).c_str());
    };
    if (state_.primary_asset == entry.identity && rename_candidate_path_.empty() &&
        ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::IsAnyItemActive() &&
        !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_F2) && permission(Operation::Rename,true).allowed)
        begin_rename();
    if (ImGui::BeginPopupContextItem("AssetContextMenu")) {
        // Also covers keyboard/context-popup activation without a mouse press.
        const auto old_primary = state_.primary_asset;
        asset_interactions_.context_target(state_,entries,entry.identity);
        if (old_primary != state_.primary_asset) synchronize_asset_selection(entries);
        draw_common_file_actions(path, entry.directory, state_.selected_assets.size() == 1,false);
        const auto reimport = permission(Operation::Reimport,is_model);
        const auto rename = permission(Operation::Rename,true);
        const bool can_delete=!project_busy && !state_.selected_assets.empty();
        if (is_model && ImGui::MenuItem(nexus::editor::i18n::text("Reimport"),nullptr,false,reimport.allowed)) {
            import_model_asset_from_path(path);
        }
        if (!entry.directory && ImGui::MenuItem(nexus::editor::i18n::text("Rename"),"F2",false,rename.allowed)) begin_rename();
        if (ImGui::MenuItem(nexus::editor::i18n::text("Delete"),"Delete",false,can_delete)) {
            request_selection_delete();
        }
        if (state_.selected_assets.size() > 1) ImGui::TextDisabled("%s",nexus::editor::i18n::text("Rename and drag require a single item."));
        else if (project_busy) ImGui::TextDisabled("Project is busy or closing.");
        else if (entry.directory) {
            if (ImGui::MenuItem(nexus::editor::i18n::text("New Folder"))) request_create_folder(path);
            if (ImGui::MenuItem(nexus::editor::i18n::text("Import Model..."))) import_model_asset(path);
        }
        ImGui::EndPopup();
    }

    if (entry.directory) {
        if (!project_busy) accept_material_drop(path);
    } else reject_game_object_prefab_drop(
        "请将 GameObject 拖到 Project 文件夹或资产网格空白区域");
    // One complete cell is the only drag source. Preserve legacy payload names
    // and path byte encoding: existing Scene/Inspector/drop targets consume them.
    const bool drag_supported = true;
    if (!ImGui::IsPopupOpen("AssetContextMenu") && rename_candidate_path_.empty() &&
        drag_supported && ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        const auto old_primary = state_.primary_asset;
        asset_interactions_.context_target(state_,entries,entry.identity);
        if (old_primary != state_.primary_asset) synchronize_asset_selection(entries);
    }
    const auto drag = permission(Operation::Drag,drag_supported);
    if (!ImGui::IsPopupOpen("AssetContextMenu") && rename_candidate_path_.empty() && drag.allowed && ImGui::BeginDragDropSource()) {
        if (is_model && asset_manager_) {
            const auto uuid=asset_manager_->model_artifact_uuid_for_source(path);
            auto model_drag=uuid ? nexus::editor::make_model_asset_drag(
                project_context_.project_uuid,model_drag_generation_,*uuid) : std::nullopt;
            if(model_drag) model_drag->scene_generation=model_drag_scene_generation_;
            // Keep the drag-start identity. A later frame/project/Scene must
            // not stamp an old drag with the new scope and make it valid again.
            if(model_drag) ImGui::SetDragDropPayload(kModelDragPayload,&*model_drag,sizeof(*model_drag),ImGuiCond_Once);
            else ImGui::TextDisabled("Model import is not ready; no Model Artifact UUID");
        } else {
            const std::string path_text = nexus::core::path_to_utf8(path);
            ImGui::SetDragDropPayload(is_material ? kMaterialDragPayload : kProjectAssetDragPayload,
                path_text.c_str(),path_text.size()+1);
        }
        ImGui::Text("%s: %s", entry.directory ? "Folder" : is_material ? "Material" : is_model ? "Model" :
            is_prefab ? "Prefab" : is_texture ? "Texture" : is_script ? "C# Script" : "Asset",
            name.c_str());
        ImGui::EndDragDropSource();
    } else if (drag_supported && !drag.allowed && ImGui::IsItemHovered() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        ImGui::SetTooltip("%s",drag.reason);
    }
    if (!rename_candidate_path_.empty() && rename_identity_ == entry.identity) {
        rename_candidate_path_ = path; // UUID-stable refresh may change the resolved path.
        rename_last_draw_frame_ = ImGui::GetFrameCount();
        const auto after_cell = ImGui::GetCursorPos();
        ImGui::SetCursorPos(ImVec2(cell_origin.x+(cell.list_view?float(layout.thumbnail_size)+8:0),
            cell_origin.y+(cell.list_view?0:float(layout.thumbnail_size))));
        ImGui::SetNextItemWidth(cell.list_view?std::max(20.f,float(layout.cell_width-layout.thumbnail_size)-8):float(layout.thumbnail_size));
        if (rename_focus_requested_ && !ImGui::IsPopupOpen("AssetContextMenu")) {
            ImGui::SetKeyboardFocusHere(); rename_focus_requested_ = false;
        }
        const bool enter = ImGui::InputText("##InlineAssetRename",rename_buffer_.data(),rename_buffer_.size(),
            ImGuiInputTextFlags_EnterReturnsTrue);
        if (is_script && ImGui::IsItemActive())
            ImGui::SetTooltip("%s", nexus::editor::i18n::text("Renaming the file keeps its C# class name and stable identity. Rename the class with your IDE."));
        const bool escape = (ImGui::IsItemActive() || ImGui::IsItemDeactivated()) && ImGui::IsKeyPressed(ImGuiKey_Escape);
        const bool finish = enter || (ImGui::IsItemDeactivated() && !rename_focus_requested_ &&
            ImGui::GetFrameCount() > rename_begin_frame_ + 1);
        if (escape || finish) {
            const auto value = sanitized_asset_filename(rename_buffer_.data());
            if (ProjectAssetInteractionController::commits_rename(nexus::core::path_to_utf8(path.stem()), value, escape)) {
                pending_rename_source_ = path;
                pending_rename_destination_ = path.parent_path() / nexus::core::path_from_utf8(
                    value + nexus::core::path_to_utf8(path.extension()));
            }
            rename_candidate_path_.clear(); rename_identity_.reset(); rename_focus_requested_ = false;
        }
        ImGui::SetCursorPos(after_cell);
    }
    ImGui::PopID(); ImGui::PopID();
}

std::optional<nexus::editor::preview::AssetPreviewQueryResult>
EditorProjectPanel::query_visible_texture_preview(
    const std::filesystem::path& path,
    bool visible) {
    if (!visible || !asset_preview_query_ || project_closing_)
        return std::nullopt;

    auto request = build_asset_preview_request(path, 64, 64, 1);
    if (!request) {
        if(nexus::assets::asset_type_from_extension(path.extension().string())!=nexus::assets::AssetType::Texture)
            return std::nullopt;
        nexus::editor::preview::AssetPreviewQueryResult failure;
        failure.state=nexus::editor::preview::AssetPreviewState::Failed;
        failure.error={nexus::editor::preview::AssetPreviewErrorType::AssetMissing,
            "Texture UUID is not registered. Refresh Project and check source .meta diagnostics.",{},
            "Visible texture cannot resolve a registered UUID; not silently NotRequested."};
        ++asset_preview_ui_stats_.preview_failed;return failure;
    }
    request->priority =
        nexus::editor::preview::AssetPreviewPriority::ProjectVisible;

    const auto result = asset_preview_query_(std::move(*request));
    ++asset_preview_ui_stats_.preview_requested;
    if (result.state == nexus::editor::preview::AssetPreviewState::Ready) {
        ++asset_preview_ui_stats_.preview_ready;
        ++asset_preview_ui_stats_.preview_cache_hit;
    } else if (result.handle.valid()) {
        ++asset_preview_ui_stats_.preview_cache_hit;
    }
    if (result.state == nexus::editor::preview::AssetPreviewState::Failed)
        ++asset_preview_ui_stats_.preview_failed;
    return result;
}

std::optional<nexus::editor::preview::AssetPreviewRequest>
EditorProjectPanel::build_asset_preview_request(
    const std::filesystem::path& path,
    std::uint32_t width,
    std::uint32_t height,
    std::uint64_t preview_settings_generation) const {
    if (!asset_manager_ || project_context_.project_uuid.empty() ||
        width == 0 || height == 0) return std::nullopt;

    const std::filesystem::path relative =
        path.lexically_normal().lexically_relative(root_path_.lexically_normal());
    if (relative.empty()) return std::nullopt;
    const auto* entry = asset_manager_->asset_registry().find_by_path(relative);
    nexus::assets::AssetType preview_asset_type =
        nexus::assets::AssetType::Unknown;
    std::string preview_asset_uuid;
    if (entry && !entry->missing &&
        (entry->type == nexus::assets::AssetType::Texture ||
         entry->type == nexus::assets::AssetType::Material)) {
        preview_asset_type = entry->type;
        preview_asset_uuid = entry->handle.uuid;
    } else if (is_model_source(path)) {
        const auto model_uuid =
            asset_manager_->model_artifact_uuid_for_source(path);
        if (model_uuid) {
            preview_asset_type = nexus::assets::AssetType::Model;
            preview_asset_uuid = *model_uuid;
        }
    }
    if (preview_asset_type == nexus::assets::AssetType::Unknown ||
        preview_asset_uuid.empty()) return std::nullopt;

    nexus::editor::preview::AssetPreviewRequest request;
    request.key.project_uuid = project_context_.project_uuid;
    request.key.asset_uuid = preview_asset_uuid;
    request.key.artifact_generation =
        asset_manager_->artifact_registry_generation();
    if(entry && entry->type==nexus::assets::AssetType::Texture)
        request.key.dependency_generation=static_cast<uint64_t>(entry->last_write_time.time_since_epoch().count())^
            (entry->file_size+0x9e3779b97f4a7c15ull);
    if(entry && entry->type==nexus::assets::AssetType::Material) {
        request.key.dependency_generation=static_cast<uint64_t>(entry->last_write_time.time_since_epoch().count())^entry->file_size;
        // Conservative dependency stamp: Registry values only, never per-row disk reads.
        // Includes all registered textures until a precise material reverse-dependency index exists.
        for(const auto& dependency:asset_manager_->asset_registry().entries())
            if(dependency.type==nexus::assets::AssetType::Texture)
                request.key.dependency_generation^=std::hash<std::string>{}(dependency.handle.uuid)^
                    static_cast<uint64_t>(dependency.last_write_time.time_since_epoch().count())^dependency.file_size;
    }
    request.key.preview_type = preview_asset_type ==
            nexus::assets::AssetType::Material
        ? nexus::editor::preview::AssetPreviewType::Material
        : preview_asset_type == nexus::assets::AssetType::Model
            ? nexus::editor::preview::AssetPreviewType::Model
            : nexus::editor::preview::AssetPreviewType::Texture;
    request.key.width = width;
    request.key.height = height;
    request.key.preview_settings_generation = preview_settings_generation;
    request.asset_type = preview_asset_type;
    request.request_generation = 1;
    request.project_lifecycle_operation_token =
        preview_project_lifecycle_token_;
    request.resolved_input_path = path;

    return request;
}
