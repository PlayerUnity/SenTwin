#pragma once

#include "../scene/GameObjectId.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <vector>

class EditorSelection {
public:
    struct ModelNodeSelection {
        GameObjectId game_object_id;
        uint32_t node_index = 0;
    };

    bool empty() const { return selected_ids_.empty(); }
    size_t size() const { return selected_ids_.size(); }
    const std::vector<GameObjectId>& selected_ids() const {
        return selected_ids_;
    }
    const GameObjectId& primary_id() const { return primary_id_; }
    // Selection interaction marker only; not a Scene revision or command history.
    std::uint64_t change_serial() const noexcept { return change_serial_; }
    bool contains(const GameObjectId& id) const;

    void select(const GameObjectId& id, bool additive = false);
    void toggle(const GameObjectId& id);
    void select_range(const std::vector<GameObjectId>& ordered_ids,
        const GameObjectId& anchor, const GameObjectId& target,
        bool additive = false);
    void select_model_node(
        const GameObjectId& model_id,
        uint32_t node_index);
    void remove(const GameObjectId& id);
    void clear();

    const std::optional<ModelNodeSelection>& model_node() const {
        return model_node_;
    }
    void clear_model_node() { if (model_node_) { model_node_.reset(); ++change_serial_; } }

private:
    std::vector<GameObjectId> selected_ids_;
    GameObjectId primary_id_;
    std::optional<ModelNodeSelection> model_node_;
    std::uint64_t change_serial_ = 0;
};
