#pragma once
#include "ProjectDirectoryDisplayList.h"
#include <span>

// Owns interaction rules, never directory-entry addresses. Hidden selections are
// retained; actual deletion is handled by the existing asset event reconciliation.
class ProjectAssetInteractionController {
public:
    enum class OpenAction { None, Directory, Asset };
    enum class Operation { Rename, Delete, Reimport, Drag };
    struct OperationResult { bool allowed; const char* reason; };
    // Right-clicking a selected item preserves the complete selection. Clicking
    // an unselected item replaces it; neither operation touches scene selection.
    bool context_target(ProjectPanelState& state,
        std::span<const ProjectDirectoryDisplayEntry> entries, const ProjectAssetIdentity& id) {
        if (std::none_of(entries.begin(),entries.end(),[&](const auto& e) { return e.identity == id; })) return false;
        if (std::find(state.selected_assets.begin(),state.selected_assets.end(),id) == state.selected_assets.end()) state.select(id);
        else { state.primary_asset = id; state.inspector_source = InspectorSelectionSource::ProjectAsset; }
        return true;
    }
    void drag_target(ProjectPanelState& state, std::span<const ProjectDirectoryDisplayEntry> entries,
        const ProjectAssetIdentity& id, bool preserve_inspector) {
        const auto source = state.inspector_source;
        context_target(state, entries, id);
        if (preserve_inspector) state.inspector_source = source;
    }
    OperationResult can_operate(const ProjectPanelState& state, const ProjectAssetIdentity& id,
        Operation operation, bool supported, bool busy) const {
        if (busy) return {false,"Project asset operations are unavailable while the project is busy or closing."};
        if (state.selected_assets.size() > 1 && operation != Operation::Delete)
            return {false,operation == Operation::Drag ? "Multi-asset drag is not supported." : "Batch asset operations are not supported."};
        if (std::find(state.selected_assets.begin(),state.selected_assets.end(),id)==state.selected_assets.end())
            return {false,"The asset is no longer selected."};
        if (!supported) return {false,"This operation is not supported for this asset type."};
        return {true,""};
    }
    void reset() { last_open_.reset(); last_open_event_ = 0; last_release_.reset(); last_release_time_ = -1; }
    static bool accepts_release(bool hovered, bool released, bool dragging, bool editing) {
        return hovered && released && !dragging && !editing;
    }
    static bool commits_rename(std::string_view before, std::string_view validated_after, bool cancelled) {
        return !cancelled && !validated_after.empty() && before != validated_after;
    }
    OpenAction release(ProjectPanelState& state, std::span<const ProjectDirectoryDisplayEntry> entries,
        const ProjectAssetIdentity& id, bool ctrl, bool shift, double time, std::uint64_t event) {
        if(ctrl||shift) {
            last_release_.reset(); last_release_time_=-1;
            return click(state,entries,id,ctrl,shift,false,event);
        }
        const bool double_click = !ctrl && !shift && last_release_ == id && time >= last_release_time_ && time - last_release_time_ < 0.4;
        last_release_ = id; last_release_time_ = time;
        return click(state, entries, id, ctrl, shift, double_click, event);
    }
    void clear(ProjectPanelState& state) { state.clear_selection(); }
    OpenAction click(ProjectPanelState& state,
        std::span<const ProjectDirectoryDisplayEntry> entries,
        const ProjectAssetIdentity& id, bool ctrl, bool shift,
        bool double_click = false, std::uint64_t event = 0) {
        const auto target = std::find_if(entries.begin(),entries.end(),
            [&](const auto& e) { return e.identity == id; });
        if (target == entries.end()) return OpenAction::None;
        if (double_click && last_open_ == id && last_open_event_ == event) return OpenAction::None;
        const auto anchor = state.selection_anchor ? std::find_if(entries.begin(),entries.end(),
            [&](const auto& e) { return e.identity == *state.selection_anchor; }) : entries.end();
        if (shift && !double_click && anchor != entries.end()) {
            if (!ctrl) state.selected_assets.clear();
            const auto first = std::min(anchor,target), last = std::max(anchor,target);
            for (auto it = first; it <= last; ++it)
                if (std::find(state.selected_assets.begin(),state.selected_assets.end(),it->identity) == state.selected_assets.end())
                    state.selected_assets.push_back(it->identity);
            state.primary_asset = id;
            state.inspector_source = InspectorSelectionSource::ProjectAsset;
        } else if (ctrl && !double_click) {
            if (std::find(state.selected_assets.begin(),state.selected_assets.end(),id) != state.selected_assets.end())
                state.remove_selection(id);
            else state.select(id,true);
            state.selection_anchor = id;
        } else {
            state.select(id);
        }
        if (ctrl || shift || !double_click || (last_open_ == id && last_open_event_ == event)) return OpenAction::None;
        last_open_ = id;
        last_open_event_ = event;
        return target->directory ? OpenAction::Directory : OpenAction::Asset;
    }
private:
    std::optional<ProjectAssetIdentity> last_open_;
    std::uint64_t last_open_event_ = 0;
    std::optional<ProjectAssetIdentity> last_release_;
    double last_release_time_ = -1;
};
