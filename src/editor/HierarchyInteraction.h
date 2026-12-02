#pragma once
#include "EditorSelection.h"
#include <optional>

namespace sentwin::editor {
struct HierarchyKeyboardContext {
    bool focused=false, routed=false, text_input=false, active_item=false;
    bool popup=false, renaming=false, application_focused=true;
};
inline bool hierarchy_keyboard_allowed(const HierarchyKeyboardContext& c) {
    return c.focused && c.routed && c.application_focused && !c.text_input &&
        !c.active_item && !c.popup && !c.renaming;
}
// The range contains expanded/filter-visible GameObjects, NOT just clipped rows.
// Primary is the last explicit target; Shift leaves its starting anchor fixed.
inline void hierarchy_select_click(EditorSelection& selection,
    const std::vector<GameObjectId>& order,GameObjectId& anchor,
    const GameObjectId& target,bool control,bool shift) {
    if(shift) {
        if(std::find(order.begin(),order.end(),anchor)==order.end()) {
            anchor=selection.primary_id();
            if(std::find(order.begin(),order.end(),anchor)==order.end()) anchor=target;
        }
        selection.select_range(order,anchor,target,control);
    } else {
        if(control) selection.toggle(target); else selection.select(target);
        anchor=target;
    }
}
inline void hierarchy_select_context(EditorSelection& selection,const GameObjectId& target) {
    if(!selection.model_node() && selection.contains(target)) selection.select(target,true);
    else selection.select(target);
}
struct HierarchyNavigationRow {
    GameObjectId object_id;
    uint32_t node_index=0;
    int depth=0;
    bool source=false, children=false, open=false;
};
enum class HierarchyDirection { Up,Down,Left,Right };
struct HierarchyNavigationResult {
    std::optional<std::size_t> selected;
    std::optional<bool> expanded;
};
inline HierarchyNavigationResult hierarchy_navigate(
    const std::vector<HierarchyNavigationRow>& rows,std::optional<std::size_t> current,
    HierarchyDirection direction) {
    if(rows.empty()) return {};
    if(!current || *current>=rows.size()) return {0,{}};
    const auto index=*current; const auto& row=rows[index];
    if(direction==HierarchyDirection::Up) return {index?index-1:0,{}};
    if(direction==HierarchyDirection::Down) return {std::min(index+1,rows.size()-1),{}};
    if(direction==HierarchyDirection::Right) {
        if(row.children&&!row.open) return {{},true};
        if(index+1<rows.size()&&rows[index+1].depth>row.depth) return {index+1,{}};
    } else {
        if(row.children&&row.open) return {{},false};
        for(auto i=index;i>0;--i) if(rows[i-1].depth<row.depth) return {i-1,{}};
    }
    return {};
}
}
