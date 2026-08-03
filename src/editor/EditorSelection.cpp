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
    if (!additive) selected_ids_.clear();
    if (!contains(id)) selected_ids_.push_back(id);
    primary_id_ = id;
    model_node_.reset();
}

void EditorSelection::select_model_node(
    const GameObjectId& model_id,
    uint32_t node_index) {
    select(model_id);
    model_node_ = ModelNodeSelection{model_id, node_index};
}

void EditorSelection::remove(const GameObjectId& id) {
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
    selected_ids_.clear();
    primary_id_ = {};
    model_node_.reset();
}
