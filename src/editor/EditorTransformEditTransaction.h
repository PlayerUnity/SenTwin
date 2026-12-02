#pragma once

#include "../scene/GameObjectId.h"
#include "../scene/Transform.h"

#include <cstdint>
#include <optional>

namespace sentwin::editor {

enum class TransformEditOperation : uint8_t {
    Position,
    Rotation,
    Scale,
};

struct TransformEditTransactionResult {
    GameObjectId game_object_id;
    Transform before;
    Transform after;
    TransformEditOperation operation = TransformEditOperation::Position;
};

class EditorTransformEditTransaction {
public:
    bool active() const { return active_; }
    const GameObjectId& game_object_id() const { return game_object_id_; }

    void begin(
        const GameObjectId& game_object_id,
        const Transform& initial,
        TransformEditOperation operation);
    void update(const Transform& current);
    std::optional<TransformEditTransactionResult> finish();
    void cancel();

private:
    bool active_ = false;
    GameObjectId game_object_id_;
    Transform before_;
    Transform after_;
    TransformEditOperation operation_ = TransformEditOperation::Position;
};

} // namespace sentwin::editor
