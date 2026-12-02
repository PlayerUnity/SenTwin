#include "EditorSelection.h"

bool EditorSelection::contains(const GameObjectId& id) const {
    return std::find(selected_ids_.begin(), selected_ids_.end(), id) !=
        selected_ids_.end();
}

void EditorSelection::select(const GameObjectId& id, bool additive) {
    if (!id.valid()) {
        if (!additive) clear();
        return;
    }
    ++change_serial_;
    if (!additive) selected_ids_.clear();
    if (!contains(id)) selected_ids_.push_back(id);
    primary_id_ = id;
    model_node_.reset();
}

void EditorSelection::toggle(const GameObjectId& id) {
    if (!id.valid()) return;
    if (contains(id)) remove(id);
    else select(id, true);
}

void EditorSelection::select_range(
    const std::vector<GameObjectId>& ordered_ids,
    const GameObjectId& anchor, const GameObjectId& target,
    bool additive) {
    const auto first = std::find(ordered_ids.begin(), ordered_ids.end(), anchor);
    const auto last = std::find(ordered_ids.begin(), ordered_ids.end(), target);
    if (last == ordered_ids.end()) return;
    if (first == ordered_ids.end()) {
        select(target, additive);
        return;
    }
    if (!additive) clear();
    const auto begin = std::min(first, last);
    const auto end = std::max(first, last);
    for (auto item = begin; item != end + 1; ++item)
        select(*item, true);
    primary_id_ = target;
}

void EditorSelection::select_model_node(
    const GameObjectId& model_id,
    uint32_t node_index) {
    select(model_id);
    model_node_ = ModelNodeSelection{model_id, node_index};
}

void EditorSelection::remove(const GameObjectId& id) {
    if (contains(id) || (model_node_ && model_node_->game_object_id == id)) ++change_serial_;
    selected_ids_.erase(
        std::remove(selected_ids_.begin(), selected_ids_.end(), id),
        selected_ids_.end());
    if (primary_id_ == id) {
        primary_id_ = selected_ids_.empty()
            ? GameObjectId{}
            : selected_ids_.back();
    }
    if (model_node_ && model_node_->game_object_id == id)
        model_node_.reset();
}

void EditorSelection::clear() {
    if (!selected_ids_.empty() || primary_id_.valid() || model_node_) ++change_serial_;
    selected_ids_.clear();
    primary_id_ = {};
    model_node_.reset();
}
