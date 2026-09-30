#include "editor/ProjectPanelState.h"
#include "editor/EditorSelection.h"
#include "editor/ProjectPanelLayout.h"
#include "editor/ProjectAssetInteractionController.h"
#include "editor/ProjectPrefabDropPolicy.h"
#include <iostream>

int main() {
    int failures = 0;
    const auto check = [&](bool value, const char* message) {
        if (!value) { std::cerr << message << '\n'; ++failures; }
    };
    const std::filesystem::path root = "E:/Project/Assets";
    ProjectPanelState state;
    state.reset("project-A", root);
    for (const float width : {80.f, 320.f, 600.f}) {
        const auto columns = project_panel_columns(width, 999.f, 8.f);
        check(columns.directory_width >= 120.f && columns.asset_width >= 180.f,
            "Narrow layout violated pane minimum widths");
        check(columns.content_width >= width, "Browser content cannot be scrolled when narrow");
    }
    check(project_panel_search_matches("AK117.FBX", "ak117") &&
        !project_panel_search_matches("AK117.FBX", "texture"), "Current-directory search mismatch");
    EditorSelection objects;
    const GameObjectId object{"stable-object"};
    objects.select(object);
    state.navigate(root / "textures");
    check(objects.primary_id() == object, "Directory navigation changed scene selection");
    auto first = ProjectPanelState::identity(root, root / "textures/a.png", "texture-uuid");
    auto moved = ProjectPanelState::identity(root, root / "renamed/b.png", "texture-uuid");
    check(first == moved, "UUID identity changed on move");
    state.select(*first);
    check(objects.primary_id() == object && state.inspector_source == InspectorSelectionSource::ProjectAsset,
        "Asset and scene selection are not isolated");
    const auto file = ProjectPanelState::identity(root, root / "misc/../readme.txt");
    check(file && file->value == "readme.txt", "Relative identity not normalized");
    check(!ProjectPanelState::identity(root, root / "../outside.txt"), "Outside path accepted");
    state.select(*file, true);
    check(state.selected_assets.size() == 2 && state.selection_anchor == first, "Additive selection lost anchor");
    state.inspector_source = InspectorSelectionSource::GameObject;
    check(state.selected_assets.size() == 2 && objects.primary_id() == object, "Inspector source switch destroyed selection");
    state.navigate(root / "models");
    check(state.go_back() && state.current_directory == root / "textures", "Back navigation failed");
    check(state.go_forward() && state.current_directory == root / "models", "Forward navigation failed");
    state.go_back(); state.navigate(root / "materials");
    check(!state.go_forward(), "New navigation retained old forward branch");
    state.search_text = "test"; state.thumbnail_size = 128;
    state.reset("project-B", root);
    check(state.selected_assets.empty() && !state.selection_anchor && state.search_text.empty() &&
        state.navigation_history.size() == 1 && state.thumbnail_size == 64 && state.project_uuid == "project-B",
        "Project switch retained old state");
    check(objects.primary_id() == object, "Panel reset modified unrelated scene selection");
    ProjectAssetInteractionController interactions;
    check(!interactions.accepts_release(true,false,false,false), "Mouse press selected before release");
    check(!interactions.accepts_release(true,true,true,false), "Drag release selected or opened asset");
    check(!interactions.accepts_release(true,true,false,true), "Rename release selected asset twice");
    check(interactions.accepts_release(true,true,false,false), "Valid cell release rejected");
    check(interactions.commits_rename("before","after",false), "Valid rename not committed");
    check(!interactions.commits_rename("before","after",true) &&
        !interactions.commits_rename("same","same",false) && !interactions.commits_rename("before","",false),
        "Escape, NoChange or invalid rename committed");
    using Entry = ProjectDirectoryDisplayEntry;
    const ProjectAssetIdentity a{ProjectAssetIdentity::Kind::AssetUuid,"a"}, b{ProjectAssetIdentity::Kind::AssetUuid,"b"},
        c{ProjectAssetIdentity::Kind::AssetUuid,"c"}, d{ProjectAssetIdentity::Kind::RelativePath,"folder"};
    std::vector<Entry> entries{{a,root/"a.png","a",false,true},{b,root/"b.png","b",false,true},
        {c,root/"c.png","c",false,true},{d,root/"folder","folder",true,false}};
    interactions.click(state,entries,a,false,false);
    check(state.selected_assets == std::vector<ProjectAssetIdentity>{a}, "Single click did not replace selection");
    interactions.click(state,entries,b,true,false);
    check(state.selected_assets.size()==2 && state.primary_asset==b, "Ctrl click did not add selection");
    interactions.click(state,entries,b,true,false);
    check(state.selected_assets == std::vector<ProjectAssetIdentity>{a} && state.primary_asset==a, "Ctrl click did not toggle off");
    interactions.click(state,entries,a,false,false);
    interactions.click(state,entries,c,false,true);
    check(state.selected_assets == std::vector<ProjectAssetIdentity>{a,b,c} && state.selection_anchor==a, "Shift range incorrect");
    std::reverse(entries.begin(),entries.end());
    interactions.click(state,entries,b,false,true);
    check(state.selected_assets == std::vector<ProjectAssetIdentity>{b,a}, "Range used stale order after sorting");
    entries[3].path=root/"renamed.png";
    check(state.primary_asset==a && state.selection_anchor==a, "Refresh or rename changed UUID selection");
    const auto refreshed = entries;
    interactions.click(state,refreshed,c,false,true);
    check(state.selected_assets==std::vector<ProjectAssetIdentity>{c,b,a}, "Rebuilt entries lost stable anchor identity");
    const std::vector<Entry> filtered{entries[0],entries[1]};
    check(state.selected_assets.size()==3, "Filtering silently cleared hidden selections");
    interactions.click(state,filtered,c,false,true);
    check(state.selected_assets==std::vector<ProjectAssetIdentity>{c} && state.selection_anchor==c, "Hidden anchor did not fall back to single selection");
    interactions.click(state,entries,d,true,true);
    check(state.selected_assets==std::vector<ProjectAssetIdentity>{c,d}, "Ctrl Shift did not append range");
    check(interactions.click(state,entries,d,false,false,true,100)==ProjectAssetInteractionController::OpenAction::Directory,
        "Directory double click did not request navigation");
    check(interactions.click(state,entries,d,false,false,true,100)==ProjectAssetInteractionController::OpenAction::None,
        "Double click opened twice");
    check(interactions.click(state,entries,b,false,false,true,101)==ProjectAssetInteractionController::OpenAction::Asset,
        "Resource double click did not request existing open route");
    interactions.click(state,entries,c,true,false,true,102);
    const auto after_double = state.selected_assets;
    interactions.click(state,entries,c,true,false,true,102);
    check(state.selected_assets==after_double, "Duplicate double event toggled selection twice");
    state.remove_selection(c);
    interactions.click(state,entries,b,false,true);
    check(state.selected_assets==std::vector<ProjectAssetIdentity>{b}, "Deleted anchor did not fall back safely");
    interactions.clear(state);
    check(state.selected_assets.empty() && !state.primary_asset && !state.selection_anchor, "Blank click failed to clear asset selection");
    check(objects.primary_id()==object, "Interactions changed GameObject selection");
    state.reset("project-C",root); interactions.reset();
    const auto valid_prefab_drop =
        nexus::editor::validate_project_prefab_drop_target(
            root, root / "prefabs", true, true);
    check(valid_prefab_drop.allowed, "Valid Assets directory rejected Prefab drop");
    check(!nexus::editor::validate_project_prefab_drop_target(
            root, root / "readme.txt", false, true).allowed,
        "Ordinary file accepted Prefab drop");
    check(!nexus::editor::validate_project_prefab_drop_target(
            root, root / "readonly", true, false).allowed,
        "Read-only directory accepted Prefab drop");
    check(!nexus::editor::validate_project_prefab_drop_target(
            root, root / "../outside", true, true).allowed,
        "Directory outside Assets accepted Prefab drop");
    check(!nexus::editor::validate_project_prefab_drop_target(
            root, root / "search-result", true, true, true).allowed,
        "Virtual search result accepted Prefab drop");
    check(!nexus::editor::should_dispatch_project_prefab_drop(
            false, true, 10, -1),
        "Cancelled drag dispatched a Prefab creation task");
    check(nexus::editor::should_dispatch_project_prefab_drop(
            true, true, 10, -1) &&
        !nexus::editor::should_dispatch_project_prefab_drop(
            true, true, 10, 10),
        "One drag delivery did not dispatch exactly once");
    check(interactions.click(state,entries,b,false,false,true,101)==ProjectAssetInteractionController::OpenAction::Asset,
        "Project reset retained old double click token");
    using Operation = ProjectAssetInteractionController::Operation;
    interactions.click(state,entries,a,false,false);
    interactions.click(state,entries,b,true,false);
    const auto anchor_before_context = state.selection_anchor;
    check(interactions.context_target(state,entries,a) && state.selected_assets.size()==2 && state.primary_asset==a &&
        state.selection_anchor==anchor_before_context, "Right click on selected item lost multi selection or anchor");
    for (const auto op : {Operation::Rename,Operation::Delete,Operation::Reimport,Operation::Drag})
        check(!interactions.can_operate(state,a,op,true,false).allowed, "Unsupported batch operation was permitted");
    check(interactions.context_target(state,entries,c) && state.selected_assets==std::vector<ProjectAssetIdentity>{c} &&
        state.primary_asset==c, "Right click on unselected item did not single select");
    check(interactions.can_operate(state,c,Operation::Rename,true,false).allowed, "Single asset rename rejected");
    check(!interactions.can_operate(state,c,Operation::Rename,true,true).allowed, "Busy project permitted rename");
    check(!interactions.can_operate(state,c,Operation::Rename,false,false).allowed, "Unsupported type permitted rename");
    check(!interactions.can_operate(state,a,Operation::Drag,true,false).allowed, "Drag of unselected asset permitted");
    const ProjectAssetIdentity missing{ProjectAssetIdentity::Kind::AssetUuid,"missing"};
    const auto before_missing = state.selected_assets;
    check(!interactions.context_target(state,entries,missing) && state.selected_assets==before_missing,
        "Stale context target changed selection");
    check(interactions.can_operate(state,c,Operation::Drag,true,false).allowed, "Single asset legacy drag rejected");
    interactions.clear(state);
    check(!interactions.can_operate(state,c,Operation::Delete,true,false).allowed, "Cleared target permitted deletion");
    check(objects.primary_id()==object, "Context/drag interactions changed scene selection");
    interactions.reset();
    check(interactions.release(state,entries,a,false,false,1.0,200) ==
        ProjectAssetInteractionController::OpenAction::None, "First release opened an asset");
    check(interactions.release(state,entries,a,true,true,1.39,201) ==
        ProjectAssetInteractionController::OpenAction::Asset && state.selected_assets == std::vector<ProjectAssetIdentity>{a},
        "Reference double release must override modifier selection");
    check(interactions.release(state,entries,a,false,false,1.80,202) ==
        ProjectAssetInteractionController::OpenAction::None, "Outside 0.4s opened asset");
    check(interactions.release(state,entries,b,false,false,1.90,203) ==
        ProjectAssetInteractionController::OpenAction::None, "Different identity counted as double click");
    interactions.click(state,entries,a,false,false);
    interactions.click(state,entries,c,true,true);
    check(state.selected_assets == std::vector<ProjectAssetIdentity>{a,c}, "Ctrl must take precedence over Shift");
    return failures ? 1 : 0;
}
